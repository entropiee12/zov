/* SPDX-License-Identifier: GPL-3.0-only */
#include "native_ir.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

static bool fail(NirError *error, const char *message)
{
    if (error)
        *error = (NirError){SIZE_MAX, SIZE_MAX, SIZE_MAX, message};
    return false;
}

static void mark_value(bool *live, size_t value)
{
    live[value] = true;
}

/* Verified i32 slots have no address-producing operation. Calls can only
 * receive copies. Restrict promotion to straight-line code so each read has
 * one reaching store, even without inlining. Reuse the optimizer workspace. */
static void promote_locals(NirFunction *function, NirBlock *block, size_t *map)
{
    if (!function->local_count || function->block_count != 1 ||
        block->end.kind != NIR_RETURN)
        return;

    size_t params = function->parameter_count;
    size_t base = params + function->local_count;
    for (size_t i = 0; i < params; ++i)
        map[i] = i;
    for (size_t i = params; i < base; ++i)
        map[i] = SIZE_MAX;

    size_t next = params;
    /* Finish the proof before changing any instruction. */
    for (size_t i = 0; i < block->instruction_count; ++i) {
        const NirInstruction *ins = &block->instructions[i];
        switch (ins->opcode) {
        case NIR_STORE_LOCAL_I32:
            map[params + ins->local_index] = map[ins->args[0]];
            map[base + i] = map[ins->args[0]];
            break;
        case NIR_LOAD_LOCAL_I32:
            if (map[params + ins->local_index] == SIZE_MAX)
                return;
            map[base + i] = map[params + ins->local_index];
            break;
        case NIR_CONST_I32:
        case NIR_ADD_I32:
        case NIR_SUB_I32:
        case NIR_MUL_I32:
        case NIR_LT_I32:
        case NIR_EQ_I32:
        case NIR_CALL:
            map[base + i] = next++;
            break;
        default:
            return;
        }
    }

    NirInstruction *instructions = (NirInstruction *)block->instructions;
    size_t retained = 0;
    for (size_t i = 0; i < block->instruction_count; ++i) {
        NirInstruction ins = instructions[i];
        if (ins.opcode == NIR_LOAD_LOCAL_I32 || ins.opcode == NIR_STORE_LOCAL_I32)
            continue;
        for (size_t j = 0; j < ins.arg_count; ++j)
            ins.args[j] = map[ins.args[j]];
        instructions[retained++] = ins;
    }
    block->end.value = map[block->end.value];
    block->instruction_count = retained;
    function->local_count = 0;
}

static bool optimize_block(NirFunction *function, NirBlock *block,
                           NirError *error, size_t function_index,
                           size_t block_index)
{
    if (block->instruction_count > SIZE_MAX - function->parameter_count -
        function->local_count - block->parameter_count)
        return fail(error, "native optimizer value table overflow");
    size_t value_count = function->parameter_count + function->local_count +
                         block->parameter_count + block->instruction_count;
    if (value_count > SIZE_MAX / sizeof(int32_t) ||
        value_count > SIZE_MAX / sizeof(size_t))
        return fail(error, "native optimizer value table overflow");
    bool *known = value_count ? calloc(value_count, sizeof(*known)) : NULL;
    int32_t *constants = value_count ? calloc(value_count, sizeof(*constants)) : NULL;
    bool *live = value_count ? calloc(value_count, sizeof(*live)) : NULL;
    size_t *remap = value_count ? malloc(value_count * sizeof(*remap)) : NULL;
    if (value_count && (!known || !constants || !live || !remap)) {
        free(known);
        free(constants);
        free(live);
        free(remap);
        return fail(error, "out of memory in native optimizer");
    }

    promote_locals(function, block, remap);
    for (size_t i = 0; i < function->parameter_count + function->local_count +
         block->parameter_count; ++i)
        remap[i] = i;
    for (size_t i = 0; i < block->instruction_count; ++i) {
        NirInstruction *instruction = (NirInstruction *)&block->instructions[i];
        size_t result = function->parameter_count + function->local_count +
                        block->parameter_count + i;
        if (instruction->opcode == NIR_CONST_I32) {
            known[result] = true;
            constants[result] = instruction->immediate;
            continue;
        }
        if ((instruction->opcode != NIR_ADD_I32 &&
             instruction->opcode != NIR_SUB_I32 &&
             instruction->opcode != NIR_MUL_I32) ||
            !known[instruction->args[0]] || !known[instruction->args[1]])
            continue;
        int64_t lhs = constants[instruction->args[0]];
        int64_t rhs = constants[instruction->args[1]];
        int64_t value = instruction->opcode == NIR_ADD_I32 ? lhs + rhs :
                        instruction->opcode == NIR_SUB_I32 ? lhs - rhs : lhs * rhs;
        if (value < INT32_MIN || value > INT32_MAX)
            continue;
        instruction->opcode = NIR_CONST_I32;
        instruction->immediate = (int32_t)value;
        instruction->arg_count = 0;
        instruction->args[0] = 0;
        instruction->args[1] = 0;
        known[result] = true;
        constants[result] = (int32_t)value;
    }

    /* Edge values need to survive compaction. The current frontend lowering
     * does not create block parameters or edge arguments, so keep those IR
     * forms intact for callers that construct them directly. */
    bool can_compact = block->parameter_count == 0 &&
                       block->end.next.arg_count == 0 &&
                       block->end.otherwise.arg_count == 0;
    if (!can_compact) {
        free(known);
        free(constants);
        free(live);
        free(remap);
        return true;
    }

    if (block->end.kind == NIR_RETURN)
        mark_value(live, block->end.value);
    else if (block->end.kind == NIR_BRANCH)
        mark_value(live, block->end.value);

    for (size_t i = block->instruction_count; i > 0; --i) {
        size_t index = i - 1;
        const NirInstruction *instruction = &block->instructions[index];
        size_t result = function->parameter_count + function->local_count + index;
        if (!live[result] && instruction->opcode != NIR_CALL &&
            instruction->opcode != NIR_ADD_I32 &&
            instruction->opcode != NIR_SUB_I32 &&
            instruction->opcode != NIR_MUL_I32 &&
            instruction->opcode != NIR_STORE_LOCAL_I32)
            continue;
        live[result] = true;
        for (size_t arg = 0; arg < instruction->arg_count; ++arg)
            mark_value(live, instruction->args[arg]);
    }

    size_t retained = 0;
    for (size_t i = 0; i < block->instruction_count; ++i) {
        size_t old_result = function->parameter_count + function->local_count + i;
        if (!live[old_result] && block->instructions[i].opcode != NIR_STORE_LOCAL_I32)
            continue;
        NirInstruction instruction = block->instructions[i];
        for (size_t arg = 0; arg < instruction.arg_count; ++arg)
            instruction.args[arg] = remap[instruction.args[arg]];
        ((NirInstruction *)block->instructions)[retained] = instruction;
        remap[old_result] = function->parameter_count + function->local_count + retained;
        ++retained;
    }
    if (block->end.kind == NIR_RETURN || block->end.kind == NIR_BRANCH)
        ((NirTerminator *)&block->end)->value = remap[block->end.value];
    if (retained != block->instruction_count) {
        /* Keep the original allocation; nir_lower_free owns the base pointer. */
        ((NirBlock *)block)->instruction_count = retained;
    }

    free(known);
    free(constants);
    free(live);
    free(remap);
    (void)function_index;
    (void)block_index;
    return true;
}

bool nir_optimize(NirProgram *program, NirOptLevel level, NirError *error)
{
    if (error)
        *error = (NirError){SIZE_MAX, SIZE_MAX, SIZE_MAX, NULL};
    if (!program || (level != NIR_OPT_NONE && level != NIR_OPT_BASIC))
        return fail(error, "invalid native optimization level");
    if (!nir_verify(program, error))
        return false;
    if (level == NIR_OPT_NONE)
        return true;

    NirFunction *functions = (NirFunction *)program->functions;
    for (size_t f = 0; f < program->function_count; ++f) {
        NirFunction *function = &functions[f];
        NirBlock *blocks = (NirBlock *)function->blocks;
        for (size_t b = 0; b < function->block_count; ++b)
            if (!optimize_block(function, &blocks[b], error, f, b))
                return false;
    }
    return nir_verify(program, error);
}
