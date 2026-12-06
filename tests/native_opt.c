#include "native_ir.h"

#include <assert.h>
#include <limits.h>
#include <string.h>

int main(void)
{
    const NirSourceLocation source = {"optimizer.zov", 7, 3};
    NirInstruction instructions[] = {
        {.opcode = NIR_CONST_I32, .immediate = 20, .source = source},
        {.opcode = NIR_CONST_I32, .immediate = 22, .source = source},
        {.opcode = NIR_ADD_I32, .args = {0, 1}, .arg_count = 2,
         .source = source},
        {.opcode = NIR_CONST_I32, .immediate = 99, .source = source},
        {.opcode = NIR_CALL, .external_name = "abs", .args = {0},
         .arg_count = 1, .source = source},
    };
    NirBlock block = {
        .instructions = instructions,
        .instruction_count = sizeof(instructions) / sizeof(instructions[0]),
        .end = {.kind = NIR_RETURN, .value = 2},
    };
    NirFunction function = {
        .blocks = &block,
        .block_count = 1,
        .name = "main",
        .exported = true,
        .source = source,
    };
    NirProgram program = {.functions = &function, .function_count = 1};
    NirError error;

    assert(nir_optimize(&program, NIR_OPT_BASIC, &error));
    assert(block.instruction_count == 3);
    assert(block.instructions[1].opcode == NIR_CONST_I32);
    assert(block.instructions[1].immediate == 42);
    assert(block.instructions[1].source.line == 7);
    assert(block.instructions[2].opcode == NIR_CALL);
    assert(strcmp(block.instructions[2].external_name, "abs") == 0);
    assert(block.end.value == 1);
    assert(function.source.file == source.file);

    NirInstruction overflow_instructions[] = {
        {.opcode = NIR_CONST_I32, .immediate = INT_MAX},
        {.opcode = NIR_CONST_I32, .immediate = 1},
        {.opcode = NIR_ADD_I32, .args = {0, 1}, .arg_count = 2},
    };
    NirBlock overflow_block = {
        .instructions = overflow_instructions,
        .instruction_count = 3,
        .end = {.kind = NIR_RETURN, .value = 2},
    };
    NirFunction overflow_function = {
        .blocks = &overflow_block,
        .block_count = 1,
        .name = "overflow_case",
    };
    NirProgram overflow_program = {
        .functions = &overflow_function,
        .function_count = 1,
    };
    assert(nir_optimize(&overflow_program, NIR_OPT_BASIC, &error));
    assert(overflow_block.instruction_count == 3);
    assert(overflow_block.instructions[2].opcode == NIR_ADD_I32);
    return 0;
}
