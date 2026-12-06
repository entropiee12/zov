/* SPDX-License-Identifier: GPL-3.0-only */
#include "native_ir.h"

static bool fail(NirError *error, size_t function, size_t block,
                 size_t instruction, const char *message)
{
    if (error)
        *error = (NirError){function, block, instruction, message};
    return false;
}

static bool value_is(const NirFunction *function, const NirBlock *block,
                     size_t before, size_t value, NirType expected)
{
    if (value < function->parameter_count)
        return expected == NIR_I32;
    if (value - function->parameter_count < function->local_count)
        return false;
    size_t index = value - function->parameter_count - function->local_count;
    if (index < block->parameter_count)
        return block->parameter_types[index] == expected;
    index -= block->parameter_count;
    if (index >= before)
        return false;
    NirOpcode op = block->instructions[index].opcode;
    NirType actual = (op == NIR_LT_I32 || op == NIR_EQ_I32) ? NIR_BOOL : NIR_I32;
    return actual == expected;
}

static const char *instruction_error(const NirProgram *program,
                                     const NirFunction *function,
                                     const NirBlock *block, size_t index)
{
    const NirInstruction *ins = &block->instructions[index];
    size_t expected;
    switch (ins->opcode) {
    case NIR_CONST_I32:
    case NIR_LOAD_LOCAL_I32:
        expected = 0;
        break;
    case NIR_STORE_LOCAL_I32:
        if (ins->local_index >= function->local_count)
            return "invalid local slot";
        expected = 1;
        break;
    case NIR_ADD_I32:
    case NIR_SUB_I32:
    case NIR_MUL_I32:
    case NIR_LT_I32:
    case NIR_EQ_I32:
        expected = 2;
        break;
    case NIR_CALL:
        if (!ins->external_name && ins->callee >= program->function_count)
            return "invalid call target";
        expected = ins->external_name ? ins->arg_count
                                      : program->functions[ins->callee].parameter_count;
        if (ins->external_name && !*ins->external_name)
            return "empty external call target";
        break;
    default:
        return "invalid opcode";
    }
    if (ins->opcode == NIR_LOAD_LOCAL_I32 &&
        ins->local_index >= function->local_count)
        return "invalid local slot";
    if (ins->arg_count > NIR_MAX_ARGS || ins->arg_count != expected)
        return "incorrect operand count";
    for (size_t i = 0; i < ins->arg_count; ++i)
        if (!value_is(function, block, index, ins->args[i], NIR_I32))
            return "operand must refer to an available i32 value";
    return NULL;
}

static const char *edge_error(const NirFunction *function,
                              const NirBlock *from, const NirEdge *edge)
{
    if (edge->target >= function->block_count)
        return "invalid branch target";
    const NirBlock *to = &function->blocks[edge->target];
    if (edge->arg_count != to->parameter_count)
        return "incorrect branch argument count";
    if (edge->arg_count && !edge->args)
        return "missing branch arguments";
    for (size_t i = 0; i < edge->arg_count; ++i)
        if (!value_is(function, from, from->instruction_count,
                      edge->args[i], to->parameter_types[i]))
            return "branch argument must have the target parameter type";
    return NULL;
}

static const char *terminator_error(const NirFunction *function,
                                    const NirBlock *block)
{
    const NirTerminator *end = &block->end;
    switch (end->kind) {
    case NIR_RETURN:
        if (!value_is(function, block, block->instruction_count, end->value, NIR_I32))
            return "return requires an available i32 value";
        return NULL;
    case NIR_BRANCH:
        if (!value_is(function, block, block->instruction_count, end->value, NIR_BOOL))
            return "conditional branch requires an available boolean";
        {
            const char *message = edge_error(function, block, &end->next);
            return message ? message : edge_error(function, block, &end->otherwise);
        }
    case NIR_JUMP:
        break;
    default:
        return "invalid terminator";
    }
    return edge_error(function, block, &end->next);
}

bool nir_verify(const NirProgram *program, NirError *error)
{
    if (error)
        *error = (NirError){SIZE_MAX, SIZE_MAX, SIZE_MAX, NULL};
    if (!program || !program->functions || !program->function_count)
        return fail(error, SIZE_MAX, SIZE_MAX, SIZE_MAX, "missing functions");
    for (size_t f = 0; f < program->function_count; ++f) {
        const NirFunction *function = &program->functions[f];
        if (function->parameter_count > NIR_MAX_ARGS ||
            function->local_count > SIZE_MAX - function->parameter_count)
            return fail(error, f, SIZE_MAX, SIZE_MAX, "too many parameters");
        if (!function->blocks || !function->block_count)
            return fail(error, f, SIZE_MAX, SIZE_MAX, "missing entry block");
        for (size_t b = 0; b < function->block_count; ++b) {
            const NirBlock *block = &function->blocks[b];
            if (block->parameter_count &&
                (b == 0 || !block->parameter_types ||
                 block->parameter_count > SIZE_MAX - function->parameter_count -
                                          function->local_count))
                return fail(error, f, b, SIZE_MAX, "invalid block parameters");
            for (size_t i = 0; i < block->parameter_count; ++i)
                if (block->parameter_types[i] != NIR_I32 &&
                    block->parameter_types[i] != NIR_BOOL)
                    return fail(error, f, b, SIZE_MAX, "invalid block parameter type");
        }
        for (size_t b = 0; b < function->block_count; ++b) {
            const NirBlock *block = &function->blocks[b];
            if ((block->instruction_count && !block->instructions) ||
                block->instruction_count > SIZE_MAX - function->parameter_count -
                function->local_count - block->parameter_count)
                return fail(error, f, b, SIZE_MAX, "invalid instruction list");
            for (size_t i = 0; i < block->instruction_count; ++i) {
                const char *message = instruction_error(program, function, block, i);
                if (message)
                    return fail(error, f, b, i, message);
            }
            const char *message = terminator_error(function, block);
            if (message)
                return fail(error, f, b, SIZE_MAX, message);
        }
    }
    return true;
}
