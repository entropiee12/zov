#include "native_ir.h"

#include <assert.h>
#include <string.h>

static void rejected(const NirProgram *program, size_t instruction,
                     const char *message)
{
    NirError error;
    assert(!nir_verify(program, &error));
    assert(error.function == 0 && error.block == 0);
    assert(error.instruction == instruction);
    assert(strstr(error.message, message));
}

int main(void)
{
    const NirType i32 = NIR_I32;
    size_t arg = 1;
    NirInstruction instructions[] = {
        {.opcode = NIR_CALL, .callee = 1, .args = {0}, .arg_count = 1},
        {.opcode = NIR_LT_I32, .args = {0, 1}, .arg_count = 2},
    };
    NirBlock blocks[] = {
        {.instructions = instructions, .instruction_count = 2,
         .end = {.kind = NIR_BRANCH, .value = 2,
                 .next = {1, &arg, 1}, .otherwise = {2, NULL, 0}}},
        {.parameter_types = &i32, .parameter_count = 1,
         .end = {.kind = NIR_RETURN, .value = 1}},
        {.end = {.kind = NIR_RETURN, .value = 0}},
    };
    const NirFunction functions[] = {
        {.parameter_count = 1, .blocks = blocks, .block_count = 3},
        {.parameter_count = 1, .blocks = &blocks[2], .block_count = 1},
    };
    const NirProgram program = {.functions = functions, .function_count = 2};
    assert(nir_verify(&program, NULL));

    instructions[0].callee = 2;
    rejected(&program, 0, "call target");
    instructions[0].callee = 1;
    instructions[0].arg_count = 0;
    rejected(&program, 0, "operand count");
    instructions[0].arg_count = 1;
    instructions[0].args[0] = 1;
    rejected(&program, 0, "available i32");
    instructions[0].args[0] = 0;

    blocks[0].end.value = 1;
    rejected(&program, SIZE_MAX, "available boolean");
    blocks[0].end.value = 2;
    blocks[0].end.otherwise.target = 3;
    rejected(&program, SIZE_MAX, "branch target");
    blocks[0].end.otherwise.target = 2;
    blocks[0].end.next.arg_count = 0;
    rejected(&program, SIZE_MAX, "branch argument count");
    blocks[0].end.next.arg_count = 1;
    arg = 2;
    rejected(&program, SIZE_MAX, "target parameter type");
    arg = 1;

    blocks[0].end = (NirTerminator){.kind = NIR_JUMP, .next = {1, &arg, 1}};
    assert(nir_verify(&program, NULL));
    return 0;
}
