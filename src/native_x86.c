/* SPDX-License-Identifier: GPL-3.0-only */
#include "native_x86.h"
#include <stdlib.h>
#include <string.h>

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

static bool emit_function(const NirProgram *program, size_t index, NirX86Abi abi,
                          uint8_t **bytes, size_t *length,
                          NirX86Call **calls, size_t *call_count,
                          NirError *error)
{
    static const unsigned sysv_registers[] = {7, 6, 2, 1, 8, 9};
    static const unsigned windows_registers[] = {1, 2, 8, 9};
    bool windows_abi = abi == NIR_X86_ABI_WINDOWS;
    const NirFunction *fn = &program->functions[index];
    size_t capacity = 64, locals = 0, temporaries = 0, ncalls = 0;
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
            const NirInstruction *ins = &block->instructions[i];
            if (ins->opcode == NIR_CALL) {
                /* The scalar budget covers CALL and the result spill. */
                size_t stack_args = windows_abi && ins->arg_count > 4
                                        ? ins->arg_count - 4 : 0;
                if (!reserve_bytes(&capacity, ins->arg_count, 7) ||
                    !reserve_bytes(&capacity, stack_args, 4) ||
                    (windows_abi && !reserve_bytes(&capacity, 1, 8)))
                    return reject(error, index, i, "x86 function too large");
                ++ncalls;
            }
        }
    }
    size_t value_base = fn->parameter_count + fn->local_count;
    if (fn->local_count > SIZE_MAX - fn->parameter_count)
        return reject(error, index, SIZE_MAX, "x86 frame too large");
    size_t scratch = value_base + locals;
    size_t limit = (INT32_MAX - 15) / 4;
    if (scratch > limit || temporaries > limit - scratch)
        return reject(error, index, SIZE_MAX, "x86 frame too large");
    size_t slots = scratch + temporaries;
    uint8_t *code = malloc(capacity);
    size_t *labels = calloc(fn->block_count, sizeof(*labels));
    Fixup *fixups = calloc(fn->block_count, 2 * sizeof(*fixups));
    size_t nfixups = 0;
    NirX86Call *relocs = ncalls ? calloc(ncalls, sizeof(*relocs)) : NULL;
    size_t next_call = 0;
    if (!code || !labels || !fixups || (ncalls && !relocs)) {
        free(relocs);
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
    for (size_t i = 0; i < fn->parameter_count; ++i) {
        if (windows_abi && i >= 4) {
            /* After push rbp, the fifth Windows argument is at rbp + 48:
             * return address, 32-byte home area, then the stack argument. */
            *p++ = 0x8b;
            *p++ = 0x45;
            *p++ = (uint8_t)(48 + 8 * (i - 4));
            slot(&p, 0x89, 0, i);
        } else {
            unsigned reg = windows_abi ? windows_registers[i] : sysv_registers[i];
            slot(&p, 0x89, reg, i);
        }
    }
    for (size_t b = 0; b < fn->block_count; ++b) {
        const NirBlock *block = &fn->blocks[b];
        labels[b] = (size_t)(p - code);
        for (size_t i = 0; i < block->instruction_count; ++i) {
            const NirInstruction *ins = &block->instructions[i];
            if (ins->opcode == NIR_CONST_I32) {
                *p++ = 0xb8;
                word(&p, (uint32_t)ins->immediate);
            } else if (ins->opcode == NIR_LOAD_LOCAL_I32) {
                slot(&p, 0x8b, 0, fn->parameter_count + ins->local_index);
            } else if (ins->opcode == NIR_CALL) {
                /* RSP is aligned by the prologue. All live values are in
                 * frame slots, so caller-saved registers need no spills. */
                if (windows_abi) {
                    /* Windows x64 requires 32 bytes of home space for every
                     * call, plus 8 bytes for each stack-passed argument. */
                    uint8_t call_area = (uint8_t)(ins->arg_count > 4 ? 48 : 32);
                    *p++ = 0x48; *p++ = 0x83; *p++ = 0xec;
                    *p++ = call_area;
                    size_t register_args = ins->arg_count < 4 ? ins->arg_count : 4;
                    for (size_t j = 0; j < register_args; ++j)
                        slot(&p, 0x8b, windows_registers[j], ins->args[j]);
                    for (size_t j = 4; j < ins->arg_count; ++j) {
                        slot(&p, 0x8b, 0, ins->args[j]);
                        *p++ = 0x89; *p++ = 0x44; *p++ = 0x24;
                        *p++ = (uint8_t)(32 + 8 * (j - 4));
                    }
                } else {
                    for (size_t j = 0; j < ins->arg_count; ++j)
                        slot(&p, 0x8b, sysv_registers[j], ins->args[j]);
                }
                *p++ = 0xe8;
                relocs[next_call++] = (NirX86Call){
                    (size_t)(p - code), ins->callee, ins->external_name
                };
                word(&p, 0);
                if (windows_abi) {
                    *p++ = 0x48; *p++ = 0x83; *p++ = 0xc4;
                    *p++ = ins->arg_count > 4 ? 48 : 32;
                }
            } else if (ins->opcode == NIR_STORE_LOCAL_I32) {
                slot(&p, 0x8b, 0, ins->args[0]);
                slot(&p, 0x89, 0, fn->parameter_count + ins->local_index);
            } else {
                slot(&p, 0x8b, 0, ins->args[0]); /* mov eax,lhs */
                if (ins->opcode == NIR_ADD_I32 || ins->opcode == NIR_SUB_I32) {
                    slot(&p, ins->opcode == NIR_ADD_I32 ? 0x03 : 0x2b, 0, ins->args[1]);
                } else if (ins->opcode == NIR_MUL_I32) {
                    *p++ = 0x0f; *p++ = 0xaf; /* imul eax,[rhs] */
                    *p++ = 0x85;
                    word(&p, 0u - 4u * (uint32_t)(ins->args[1] + 1));
                } else {
                    slot(&p, 0x3b, 0, ins->args[1]); /* cmp eax,rhs */
                    *p++ = 0x0f;
                    *p++ = ins->opcode == NIR_LT_I32 ? 0x9c : 0x94;
                    *p++ = 0xc0; /* setl/sete al */
                    *p++ = 0x0f; *p++ = 0xb6; *p++ = 0xc0; /* movzx eax,al */
                }
            }
            slot(&p, 0x89, 0, value_base + block->parameter_count + i);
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
                emit_edge(&p, &end->next, value_base, scratch, &fixups[nfixups++]);
                word(&skip, (uint32_t)(p - (skip + 4)));
                emit_edge(&p, &end->otherwise, value_base, scratch, &fixups[nfixups++]);
            } else {
                emit_edge(&p, &end->next, value_base, scratch, &fixups[nfixups++]);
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
    *calls = relocs;
    *call_count = ncalls;
    *bytes = code;
    *length = (size_t)(p - code);
    return true;
}


bool nir_x86_emit_relocatable(const NirProgram *program, size_t index,
                              uint8_t **bytes, size_t *length,
                              NirX86Call **calls, size_t *call_count,
                              NirError *error)
{
    *bytes = NULL;
    *length = 0;
    *calls = NULL;
    *call_count = 0;
    if (!nir_verify(program, error))
        return false;
    if (index >= program->function_count)
        return reject(error, index, SIZE_MAX, "invalid function index");
    return emit_function(program, index, NIR_X86_ABI_SYSV, bytes, length,
                         calls, call_count, error);
}

typedef struct {
    uint8_t *bytes;
    NirX86Call *calls;
    size_t call_count;
} EmittedFunction;

bool nir_x86_emit_program_for_abi(
    const NirProgram *program, NirX86Abi abi, uint8_t **bytes, size_t *length,
    NirX86Function **functions, NirX86Relocation **relocations,
    size_t *relocation_count, NirError *error)
{
    *bytes = NULL;
    *length = 0;
    *functions = NULL;
    *relocations = NULL;
    *relocation_count = 0;
    if (!nir_verify(program, error))
        return false;
    if (abi != NIR_X86_ABI_SYSV && abi != NIR_X86_ABI_WINDOWS)
        return reject(error, SIZE_MAX, SIZE_MAX, "invalid x86-64 ABI");

    size_t count = program->function_count;
    EmittedFunction *code = calloc(count, sizeof(*code));
    NirX86Function *layout = calloc(count, sizeof(*layout));
    uint8_t *text = NULL;
    size_t total = 0;
    NirX86Relocation *external = NULL;
    size_t external_count = 0;
    if (!code || !layout) {
        reject(error, SIZE_MAX, SIZE_MAX, "out of memory laying out x86 functions");
        goto cleanup;
    }
    for (size_t f = 0; f < count; ++f) {
        if (!emit_function(program, f, abi, &code[f].bytes, &layout[f].length,
                           &code[f].calls, &code[f].call_count, error))
            goto cleanup;
        if (layout[f].length > INT32_MAX - total) {
            reject(error, f, SIZE_MAX, "x86 text section too large");
            goto cleanup;
        }
        layout[f].offset = total;
        total += layout[f].length;
    }
    /* Bounding the entire image guarantees every internal call fits rel32. */
    text = malloc(total);
    if (!text) {
        reject(error, SIZE_MAX, SIZE_MAX, "out of memory assembling x86 text");
        goto cleanup;
    }
    for (size_t f = 0; f < count; ++f) {
        size_t offset = layout[f].offset;
        memcpy(text + offset, code[f].bytes, layout[f].length);
        for (size_t i = 0; i < code[f].call_count; ++i) {
            NirX86Call call = code[f].calls[i];
            size_t field_offset = offset + call.offset;
            if (call.external_name)
                continue;
            int64_t displacement = (int64_t)layout[call.callee].offset -
                                   (int64_t)(field_offset + 4);
            uint8_t *field = text + field_offset;
            word(&field, (uint32_t)displacement);
        }
    }
    for (size_t f = 0; f < count; ++f)
        for (size_t i = 0; i < code[f].call_count; ++i)
            external_count += code[f].calls[i].external_name != NULL;
    external = external_count ? calloc(external_count, sizeof(*external)) : NULL;
    if (external_count && !external) {
        reject(error, SIZE_MAX, SIZE_MAX, "out of memory recording x86 relocations");
        free(text);
        text = NULL;
        goto cleanup;
    }
    size_t next_external = 0;
    for (size_t f = 0; f < count; ++f)
        for (size_t i = 0; i < code[f].call_count; ++i)
            if (code[f].calls[i].external_name)
                external[next_external++] = (NirX86Relocation){
                    layout[f].offset + code[f].calls[i].offset,
                    code[f].calls[i].external_name
                };

cleanup:
    if (code) {
        for (size_t f = 0; f < count; ++f) {
            free(code[f].bytes);
            free(code[f].calls);
        }
    }
    free(code);
    if (!text) {
        free(layout);
        free(external);
        return false;
    }
    *bytes = text;
    *length = total;
    *functions = layout;
    *relocations = external;
    *relocation_count = external_count;
    return true;
}

bool nir_x86_emit_program_with_relocations(
    const NirProgram *program, uint8_t **bytes, size_t *length,
    NirX86Function **functions, NirX86Relocation **relocations,
    size_t *relocation_count, NirError *error)
{
    return nir_x86_emit_program_for_abi(
        program, NIR_X86_ABI_SYSV, bytes, length, functions, relocations,
        relocation_count, error);
}

bool nir_x86_emit_program(const NirProgram *program, uint8_t **bytes,
                          size_t *length, NirX86Function **functions,
                          NirError *error)
{
    NirX86Relocation *relocations;
    size_t relocation_count;
    if (!nir_x86_emit_program_with_relocations(
            program, bytes, length, functions, &relocations,
            &relocation_count, error))
        return false;
    free(relocations);
    if (!relocation_count)
        return true;
    free(*functions);
    free(*bytes);
    *functions = NULL;
    *bytes = NULL;
    *length = 0;
    return reject(error, SIZE_MAX, SIZE_MAX,
                  "external calls require relocation output");
}

bool nir_x86_emit(const NirProgram *program, size_t index, uint8_t **bytes,
                  size_t *length, NirError *error)
{
    NirX86Call *calls;
    size_t count;
    if (!nir_x86_emit_relocatable(program, index, bytes, length, &calls, &count, error))
        return false;
    free(calls);
    if (!count)
        return true;
    free(*bytes);
    *bytes = NULL;
    *length = 0;
    return reject(error, index, SIZE_MAX, "x86 calls require relocation");
}
