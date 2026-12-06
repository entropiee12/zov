/* SPDX-License-Identifier: GPL-3.0-only */
#include "native_aarch64.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

static void emit_word(uint8_t **cursor, uint32_t word)
{
    for (unsigned i = 0; i < 4; ++i) {
        *(*cursor)++ = (uint8_t)word;
        word >>= 8;
    }
}

static bool reject(NirError *error, size_t function, size_t instruction,
                   const char *message)
{
    if (error)
        *error = (NirError){function, 0, instruction, message};
    return false;
}

static void load_w(uint8_t **cursor, unsigned reg, size_t slot)
{
    emit_word(cursor, 0xb94003e0u | ((uint32_t)slot << 10) | reg);
}

static void store_w(uint8_t **cursor, unsigned reg, size_t slot)
{
    emit_word(cursor, 0xb90003e0u | ((uint32_t)slot << 10) | reg);
}

typedef struct {
    size_t instruction;
    size_t target;
} BranchFixup;

static bool reserve_words(size_t *capacity, size_t count, size_t words)
{
    if (count > (SIZE_MAX - *capacity) / (words * 4))
        return false;
    *capacity += count * words * 4;
    return true;
}

static void emit_edge(uint8_t *code, uint8_t **cursor, const NirEdge *edge,
                      size_t parameters, size_t scratch, BranchFixup *fixup)
{
    for (size_t i = 0; i < edge->arg_count; ++i) {
        load_w(cursor, 9, edge->args[i]);
        store_w(cursor, 9, scratch + i);
    }
    for (size_t i = 0; i < edge->arg_count; ++i) {
        load_w(cursor, 9, scratch + i);
        store_w(cursor, 9, parameters + i);
    }
    fixup->instruction = (size_t)(*cursor - code);
    fixup->target = edge->target;
    emit_word(cursor, 0x14000000u); /* b */
}

static bool patch_branch(uint8_t *code, size_t instruction, size_t target,
                         bool conditional)
{
    int64_t delta = (int64_t)target - (int64_t)instruction;
    if ((delta & 3) != 0)
        return false;
    int64_t words = delta / 4;
    uint32_t encoded;
    if (conditional) {
        if (words < -(INT64_C(1) << 18) || words >= (INT64_C(1) << 18))
            return false;
        encoded = 0x34000000u | (((uint32_t)words & 0x7ffffu) << 5);
    } else {
        if (words < -(INT64_C(1) << 25) || words >= (INT64_C(1) << 25))
            return false;
        encoded = 0x14000000u | ((uint32_t)words & 0x03ffffffu);
    }
    uint8_t *at = code + instruction;
    emit_word(&at, encoded);
    return true;
}

static bool emit_function(const NirProgram *program, size_t index,
                          uint8_t **bytes, size_t *length,
                          NirAArch64Call **calls, size_t *call_count,
                          NirError *error)
{
    const NirFunction *fn = &program->functions[index];
    size_t capacity = 64, locals = 0, temporaries = 0, ncalls = 0;
    for (size_t b = 0; b < fn->block_count; ++b) {
        const NirBlock *block = &fn->blocks[b];
        size_t values = block->parameter_count + block->instruction_count;
        if (values > locals)
            locals = values;
        if (block->parameter_count > temporaries)
            temporaries = block->parameter_count;
        if (!reserve_words(&capacity, block->instruction_count, 8) ||
            !reserve_words(&capacity, block->end.next.arg_count, 6) ||
            (block->end.kind == NIR_BRANCH &&
             !reserve_words(&capacity, block->end.otherwise.arg_count, 6)) ||
            !reserve_words(&capacity, 2, 8))
            return reject(error, index, SIZE_MAX, "AArch64 function too large");
        for (size_t i = 0; i < block->instruction_count; ++i) {
            const NirInstruction *ins = &block->instructions[i];
            if (ins->opcode == NIR_CALL) {
                if (!reserve_words(&capacity, ins->arg_count, 2))
                    return reject(error, index, i, "AArch64 function too large");
                ++ncalls;
            }
        }
    }
    if (fn->local_count > SIZE_MAX - fn->parameter_count)
        return reject(error, index, SIZE_MAX, "AArch64 frame too large");
    size_t value_base = fn->parameter_count + fn->local_count;
    size_t scratch = value_base + locals;
    if (scratch > (UINT32_MAX / 4) - temporaries)
        return reject(error, index, SIZE_MAX, "AArch64 frame too large");
    size_t slots = scratch + temporaries;
    size_t frame_bytes = (slots * 4 + 15) & ~(size_t)15;
    if (frame_bytes > 4095)
        return reject(error, index, SIZE_MAX, "AArch64 frame exceeds immediate range");

    size_t *labels = calloc(fn->block_count, sizeof(*labels));
    BranchFixup *fixups = calloc(fn->block_count * 3, sizeof(*fixups));
    NirAArch64Call *relocs = ncalls ? calloc(ncalls, sizeof(*relocs)) : NULL;
    uint8_t *code = malloc(capacity);
    if (!labels || !fixups || (ncalls && !relocs) || !code) {
        free(labels);
        free(fixups);
        free(relocs);
        free(code);
        return reject(error, index, SIZE_MAX, "out of memory");
    }

    uint8_t *p = code;
    emit_word(&p, 0xa9bf7bfdu); /* stp x29, x30, [sp, #-16]! */
    emit_word(&p, 0x910003fdu); /* mov x29, sp */
    if (frame_bytes)
        emit_word(&p, 0xd10003ffu | ((uint32_t)frame_bytes << 10)); /* sub sp, sp, #frame */
    for (size_t i = 0; i < fn->parameter_count; ++i)
        store_w(&p, (unsigned)i, i);

    size_t nfixups = 0, next_call = 0;
    for (size_t b = 0; b < fn->block_count; ++b) {
        const NirBlock *block = &fn->blocks[b];
        labels[b] = (size_t)(p - code);
        for (size_t i = 0; i < block->instruction_count; ++i) {
            const NirInstruction *ins = &block->instructions[i];
            if (ins->opcode == NIR_CONST_I32) {
                uint32_t value = (uint32_t)ins->immediate;
                emit_word(&p, 0x52800000u | ((value & 0xffffu) << 5)); /* movz w0, #lo */
                if (value >> 16)
                    emit_word(&p, 0x72a00000u | (((value >> 16) & 0xffffu) << 5)); /* movk w0, #hi, lsl #16 */
            } else if (ins->opcode == NIR_LOAD_LOCAL_I32) {
                load_w(&p, 0, fn->parameter_count + ins->local_index);
            } else if (ins->opcode == NIR_STORE_LOCAL_I32) {
                load_w(&p, 0, ins->args[0]);
                store_w(&p, 0, fn->parameter_count + ins->local_index);
            } else if (ins->opcode == NIR_CALL) {
                for (size_t j = 0; j < ins->arg_count; ++j)
                    load_w(&p, (unsigned)j, ins->args[j]);
                relocs[next_call++] = (NirAArch64Call){
                    (size_t)(p - code), ins->callee, ins->external_name
                };
                emit_word(&p, 0x94000000u); /* bl */
            } else {
                load_w(&p, 0, ins->args[0]);
                load_w(&p, 1, ins->args[1]);
                if (ins->opcode == NIR_ADD_I32)
                    emit_word(&p, 0x0b010000u); /* add w0, w0, w1 */
                else if (ins->opcode == NIR_SUB_I32)
                    emit_word(&p, 0x4b010000u); /* sub w0, w0, w1 */
                else if (ins->opcode == NIR_MUL_I32)
                    emit_word(&p, 0x1b017c00u); /* mul w0, w0, w1 */
                else {
                    emit_word(&p, 0x6b01001fu); /* cmp w0, w1 */
                    uint32_t inverse = ins->opcode == NIR_LT_I32 ? 10u : 1u;
                    emit_word(&p, 0x1a9f07e0u | (inverse << 12)); /* cset w0, lt/eq */
                }
            }
            store_w(&p, 0, value_base + block->parameter_count + i);
        }
        const NirTerminator *end = &block->end;
        if (end->kind == NIR_RETURN) {
            load_w(&p, 0, end->value);
            if (frame_bytes)
                emit_word(&p, 0x910003ffu | ((uint32_t)frame_bytes << 10)); /* add sp, sp, #frame */
            emit_word(&p, 0xa8c17bfdu); /* ldp x29, x30, [sp], #16 */
            emit_word(&p, 0xd65f03c0u); /* ret */
        } else if (end->kind == NIR_BRANCH) {
            load_w(&p, 0, end->value);
            size_t conditional = (size_t)(p - code);
            emit_word(&p, 0x34000000u); /* cbz w0, false edge */
            emit_edge(code, &p, &end->next, value_base, scratch,
                      &fixups[nfixups++]);
            size_t false_edge = (size_t)(p - code);
            if (!patch_branch(code, conditional, false_edge, true))
                goto branch_range;
            emit_edge(code, &p, &end->otherwise, value_base, scratch,
                      &fixups[nfixups++]);
        } else {
            emit_edge(code, &p, &end->next, value_base, scratch,
                      &fixups[nfixups++]);
        }
    }
    for (size_t i = 0; i < nfixups; ++i)
        if (!patch_branch(code, fixups[i].instruction, labels[fixups[i].target], false))
            goto branch_range;

    free(labels);
    free(fixups);
    *calls = relocs;
    *call_count = ncalls;
    *bytes = code;
    *length = (size_t)(p - code);
    return true;

branch_range:
    reject(error, index, SIZE_MAX, "AArch64 branch out of range");
    goto fail;
fail:
    free(labels);
    free(fixups);
    free(relocs);
    free(code);
    return false;
}

bool nir_aarch64_emit_program_with_relocations(
    const NirProgram *program, uint8_t **bytes, size_t *length,
    NirNativeFunction **functions, NirNativeRelocation **relocations,
    size_t *relocation_count, NirError *error)
{
    *bytes = NULL;
    *length = 0;
    *functions = NULL;
    *relocations = NULL;
    *relocation_count = 0;
    if (!nir_verify(program, error))
        return false;

    size_t count = program->function_count;
    uint8_t **code = calloc(count, sizeof(*code));
    size_t *sizes = calloc(count, sizeof(*sizes));
    NirAArch64Call **calls = calloc(count, sizeof(*calls));
    size_t *call_counts = calloc(count, sizeof(*call_counts));
    NirNativeFunction *layout = calloc(count, sizeof(*layout));
    if (!code || !sizes || !calls || !call_counts || !layout) {
        reject(error, SIZE_MAX, SIZE_MAX, "out of memory laying out AArch64 functions");
        goto cleanup;
    }
    size_t total = 0;
    for (size_t f = 0; f < count; ++f) {
        if (!emit_function(program, f, &code[f], &sizes[f], &calls[f],
                           &call_counts[f], error))
            goto cleanup;
        if (sizes[f] > SIZE_MAX - total) {
            reject(error, f, SIZE_MAX, "AArch64 text section too large");
            goto cleanup;
        }
        layout[f] = (NirNativeFunction){total, sizes[f]};
        total += sizes[f];
    }

    uint8_t *text = malloc(total ? total : 1);
    size_t external_count = 0;
    if (!text) {
        reject(error, SIZE_MAX, SIZE_MAX, "out of memory assembling AArch64 text");
        goto cleanup;
    }
    for (size_t f = 0; f < count; ++f) {
        memcpy(text + layout[f].offset, code[f], sizes[f]);
        for (size_t c = 0; c < call_counts[f]; ++c) {
            NirAArch64Call call = calls[f][c];
            size_t offset = layout[f].offset + call.offset;
            if (call.external_name) {
                ++external_count;
                continue;
            }
            int64_t delta = (int64_t)layout[call.callee].offset - (int64_t)offset;
            if ((delta & 3) != 0 || delta < -(INT64_C(1) << 27) ||
                delta >= (INT64_C(1) << 27)) {
                free(text);
                reject(error, f, SIZE_MAX, "AArch64 call out of range");
                goto cleanup;
            }
            uint8_t *at = text + offset;
            emit_word(&at, 0x94000000u | ((uint32_t)(delta / 4) & 0x03ffffffu));
        }
    }
    NirNativeRelocation *external = external_count
                                         ? calloc(external_count, sizeof(*external))
                                         : NULL;
    if (external_count && !external) {
        free(text);
        reject(error, SIZE_MAX, SIZE_MAX, "out of memory recording AArch64 relocations");
        goto cleanup;
    }
    size_t next = 0;
    for (size_t f = 0; f < count; ++f)
        for (size_t c = 0; c < call_counts[f]; ++c)
            if (calls[f][c].external_name)
                external[next++] = (NirNativeRelocation){
                    layout[f].offset + calls[f][c].offset,
                    calls[f][c].external_name
                };

    for (size_t f = 0; f < count; ++f) {
        free(code[f]);
        free(calls[f]);
    }
    free(code);
    free(calls);
    free(call_counts);
    free(sizes);
    *bytes = text;
    *length = total;
    *functions = layout;
    *relocations = external;
    *relocation_count = external_count;
    return true;

cleanup:
    if (code)
        for (size_t f = 0; f < count; ++f)
            free(code[f]);
    if (calls)
        for (size_t f = 0; f < count; ++f)
            free(calls[f]);
    free(code);
    free(sizes);
    free(calls);
    free(call_counts);
    free(layout);
    return false;
}
