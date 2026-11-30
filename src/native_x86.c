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
    const NirBlock *block = fn->blocks;
    if (fn->block_count != 1 || block->end.kind != NIR_RETURN)
        return reject(error, index, SIZE_MAX, "x86 branches are unsupported");
    size_t count = block->instruction_count;
    size_t slots = fn->parameter_count + count;
    if (slots > (INT32_MAX - 15) / 4 || count > (SIZE_MAX - 64) / 24)
        return reject(error, index, SIZE_MAX, "x86 function too large");
    for (size_t i = 0; i < count; ++i)
        if (block->instructions[i].opcode == NIR_CALL)
            return reject(error, index, i, "x86 calls are unsupported");

    /* 64 bytes cover frame setup, six parameter spills and return.
     * A comparison is the longest instruction expansion at 24 bytes. */
    uint8_t *code = malloc(64 + count * 24);
    if (!code)
        return reject(error, index, SIZE_MAX, "out of memory");
    uint8_t *p = code;
    *p++ = 0x55;                         /* push rbp */
    *p++ = 0x48; *p++ = 0x89; *p++ = 0xe5; /* mov rbp,rsp */
    *p++ = 0x48; *p++ = 0x81; *p++ = 0xec; /* sub rsp,frame */
    word(&p, ((uint32_t)slots * 4 + 15) & ~15u);
    for (size_t i = 0; i < fn->parameter_count; ++i)
        slot(&p, 0x89, registers[i], i);
    for (size_t i = 0; i < count; ++i) {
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
        slot(&p, 0x89, 0, fn->parameter_count + i);
    }
    slot(&p, 0x8b, 0, block->end.value);
    *p++ = 0xc9; /* leave */
    *p++ = 0xc3; /* ret */
    *bytes = code;
    *length = (size_t)(p - code);
    return true;
}
