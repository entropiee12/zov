#include "native_x86.h"
#include <stdlib.h>

static void word(uint8_t **cursor, uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i) {
        *(*cursor)++ = (uint8_t)value;
        value >>= 8;
    }
}

/* ModRM selects a register and an RBP-relative disp32 memory operand. */
static void slot(uint8_t **cursor, unsigned opcode, unsigned reg, size_t id)
{
    if (reg >= 8)
        *(*cursor)++ = 0x44;
    *(*cursor)++ = (uint8_t)opcode;
    *(*cursor)++ = (uint8_t)(0x85 | ((reg & 7) << 3));
    word(cursor, 0u - 4u * (uint32_t)(id + 1));
}

static bool reject(NirError *error, size_t function, size_t instruction,
                   const char *message)
{
    if (error)
        *error = (NirError){function, 0, instruction, message};
    return false;
}

typedef struct {
    uint8_t *field;
    size_t target;
} Fixup;

static bool reserve_bytes(size_t *capacity, size_t count, size_t width)
{
    if (count > (INT32_MAX - *capacity) / width)
        return false;
    *capacity += count * width;
    return true;
}

/* Block-local values share slots because only edge arguments survive a
 * transfer. Stage all sources before overwriting any destination slot. */
static void emit_edge(uint8_t **p, const NirEdge *edge, size_t parameters,
                      size_t scratch, Fixup *fixup)
{
    for (size_t i = 0; i < edge->arg_count; ++i) {
        slot(p, 0x8b, 0, edge->args[i]);
        slot(p, 0x89, 0, scratch + i);
    }
    for (size_t i = 0; i < edge->arg_count; ++i) {
        slot(p, 0x8b, 0, scratch + i);
        slot(p, 0x89, 0, parameters + i);
    }
    *(*p)++ = 0xe9;
    *fixup = (Fixup){*p, edge->target};
    word(p, 0);
}

bool nir_x86_emit(const NirProgram *program, size_t index, uint8_t **bytes,
                  size_t *length, NirError *error)
{
    static const unsigned registers[] = {7, 6, 2, 1, 8, 9};
    *bytes = NULL;
    *length = 0;
    if (!nir_verify(program, error))
        return false;
    if (index >= program->function_count)
        return reject(error, index, SIZE_MAX, "invalid function index");
    const NirFunction *fn = &program->functions[index];
    size_t capacity = 64, locals = 0, temporaries = 0;
    for (size_t b = 0; b < fn->block_count; ++b) {
        const NirBlock *block = &fn->blocks[b];
        size_t values = block->parameter_count + block->instruction_count;
        if (values > locals)
            locals = values;
        if (block->parameter_count > temporaries)
            temporaries = block->parameter_count;
        /* Budget 24 bytes per scalar instruction, 24 per copied edge
         * argument and 32 for the terminator and both branch opcodes. */
        if (!reserve_bytes(&capacity, 1, 32) ||
            !reserve_bytes(&capacity, block->instruction_count, 24) ||
            (block->end.kind != NIR_RETURN &&
             !reserve_bytes(&capacity, block->end.next.arg_count, 24)) ||
            (block->end.kind == NIR_BRANCH &&
             !reserve_bytes(&capacity, block->end.otherwise.arg_count, 24)))
            return reject(error, index, SIZE_MAX, "x86 function too large");
        for (size_t i = 0; i < block->instruction_count; ++i) {
            if (block->instructions[i].opcode == NIR_CALL) {
                if (error)
                    *error = (NirError){index, b, i, "x86 calls are unsupported"};
                return false;
            }
        }
    }
    size_t scratch = fn->parameter_count + locals;
    size_t limit = (INT32_MAX - 15) / 4;
    if (scratch > limit || temporaries > limit - scratch)
        return reject(error, index, SIZE_MAX, "x86 frame too large");
    size_t slots = scratch + temporaries;
    uint8_t *code = malloc(capacity);
    size_t *labels = calloc(fn->block_count, sizeof(*labels));
    Fixup *fixups = calloc(fn->block_count, 2 * sizeof(*fixups));
    size_t nfixups = 0;
    if (!code || !labels || !fixups) {
        free(code);
        free(labels);
        free(fixups);
        return reject(error, index, SIZE_MAX, "out of memory");
    }
    uint8_t *p = code;
    *p++ = 0x55;                         /* push rbp */
    *p++ = 0x48; *p++ = 0x89; *p++ = 0xe5; /* mov rbp,rsp */
    *p++ = 0x48; *p++ = 0x81; *p++ = 0xec; /* sub rsp,frame */
    word(&p, ((uint32_t)slots * 4 + 15) & ~15u);
    for (size_t i = 0; i < fn->parameter_count; ++i)
        slot(&p, 0x89, registers[i], i);
    for (size_t b = 0; b < fn->block_count; ++b) {
        const NirBlock *block = &fn->blocks[b];
        labels[b] = (size_t)(p - code);
        for (size_t i = 0; i < block->instruction_count; ++i) {
            const NirInstruction *ins = &block->instructions[i];
            if (ins->opcode == NIR_CONST_I32) {
                *p++ = 0xb8;
                word(&p, (uint32_t)ins->immediate);
            } else {
                slot(&p, 0x8b, 0, ins->args[0]); /* mov eax,lhs */
                if (ins->opcode == NIR_ADD_I32 || ins->opcode == NIR_SUB_I32) {
                    slot(&p, ins->opcode == NIR_ADD_I32 ? 0x03 : 0x2b, 0, ins->args[1]);
                } else {
                    slot(&p, 0x3b, 0, ins->args[1]); /* cmp eax,rhs */
                    *p++ = 0x0f;
                    *p++ = ins->opcode == NIR_LT_I32 ? 0x9c : 0x94;
                    *p++ = 0xc0; /* setl/sete al */
                    *p++ = 0x0f; *p++ = 0xb6; *p++ = 0xc0; /* movzx eax,al */
                }
            }
            slot(&p, 0x89, 0, fn->parameter_count + block->parameter_count + i);
        }
        const NirTerminator *end = &block->end;
        if (end->kind == NIR_RETURN) {
            slot(&p, 0x8b, 0, end->value);
            *p++ = 0xc9;
            *p++ = 0xc3;
        } else {
            if (end->kind == NIR_BRANCH) {
                slot(&p, 0x8b, 0, end->value);
                *p++ = 0x85; *p++ = 0xc0; /* test eax,eax */
                *p++ = 0x0f; *p++ = 0x84; /* jz false edge */
                uint8_t *skip = p;
                word(&p, 0);
                emit_edge(&p, &end->next, fn->parameter_count, scratch, &fixups[nfixups++]);
                word(&skip, (uint32_t)(p - (skip + 4)));
                emit_edge(&p, &end->otherwise, fn->parameter_count, scratch, &fixups[nfixups++]);
            } else {
                emit_edge(&p, &end->next, fn->parameter_count, scratch, &fixups[nfixups++]);
            }
        }
    }
    /* The checked function-size bound makes every relative offset fit rel32. */
    for (size_t i = 0; i < nfixups; ++i) {
        uint8_t *field = fixups[i].field;
        word(&field, (uint32_t)((code + labels[fixups[i].target]) - (field + 4)));
    }
    free(labels);
    free(fixups);
    *bytes = code;
    *length = (size_t)(p - code);
    return true;
}
