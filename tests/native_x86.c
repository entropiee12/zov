#include "native_x86.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void emit_calls(const char *symbol)
{
    const NirInstruction instructions[] = {
        {.opcode=NIR_CALL, .callee=1, .args={5,4,3,2,1,0}, .arg_count=6},
        {.opcode=NIR_CALL, .callee=2},
        {.opcode=NIR_ADD_I32, .args={6,7}, .arg_count=2},
        {.opcode=NIR_SUB_I32, .args={8,0}, .arg_count=2}
    };
    const NirInstruction subtract = {.opcode=NIR_SUB_I32, .args={0,5}, .arg_count=2};
    const NirInstruction constant = {.opcode=NIR_CONST_I32, .immediate=7};
    const NirBlock blocks[] = {
        {.instructions=instructions, .instruction_count=4, .end={.kind=NIR_RETURN,.value=9}},
        {.instructions=&subtract, .instruction_count=1, .end={.kind=NIR_RETURN,.value=6}},
        {.instructions=&constant, .instruction_count=1, .end={.kind=NIR_RETURN,.value=0}}
    };
    const NirFunction functions[] = {
        {.parameter_count=6, .blocks=&blocks[0], .block_count=1},
        {.parameter_count=6, .blocks=&blocks[1], .block_count=1},
        {.blocks=&blocks[2], .block_count=1},
    };
    const NirProgram program = {functions, 3};
    for (size_t f = 0; f < program.function_count; ++f) {
        uint8_t *bytes;
        size_t len, count, call = 0;
        NirX86Call *calls;
        assert(nir_x86_emit_relocatable(&program, f, &bytes, &len, &calls, &count, NULL));
        assert(count == (f == 0 ? 2u : 0u));
        if (f == 0)
            printf(".globl %s_call\n%s_call:\n", symbol, symbol);
        printf("Lcallee%zu:\n", f);
        for (size_t i = 0; i < len;) {
            if (call < count && i == calls[call].offset) {
                assert(i && bytes[i - 1] == 0xe8 && len - i >= 4);
                printf(".long Lcallee%zu - . - 4\n", calls[call++].callee);
                i += 4;
            } else {
                printf(".byte %u\n", (unsigned)bytes[i++]);
            }
        }
        assert(call == count);
        free(calls);
        free(bytes);
    }
}

int main(int argc, char **argv)
{
    NirInstruction ops[] = {
        {.opcode=NIR_CONST_I32, .immediate=-3},
        {.opcode=NIR_ADD_I32, .args={5,6}, .arg_count=2},
        {.opcode=NIR_SUB_I32, .args={7,0}, .arg_count=2},
        {.opcode=NIR_LT_I32, .args={0,5}, .arg_count=2},
        {.opcode=NIR_EQ_I32, .args={0,5}, .arg_count=2}
    };
    NirBlock block = {.instructions=ops, .instruction_count=5,
                      .end={.kind=NIR_RETURN, .value=8}};
    NirFunction fn = {.parameter_count=6, .blocks=&block, .block_count=1};
    /* Loop once for negative a, swapping x and y on the self-edge. */
    NirType types[] = {NIR_I32,NIR_I32,NIR_I32};
    size_t initial[] = {0,5,0}, swap[] = {7,6,9}, finish[] = {6,7}, second[] = {7};
    NirInstruction loop[] = {
        {.opcode=NIR_CONST_I32, .immediate=0},
        {.opcode=NIR_LT_I32, .args={8,9}, .arg_count=2},
    };
    NirInstruction equal = {.opcode=NIR_EQ_I32, .args={6,5}, .arg_count=2};
    NirBlock blocks[] = {
        {.end={.kind=NIR_JUMP, .next={1,initial,3}}},
        {.parameter_types=types, .parameter_count=3, .instructions=loop,
         .instruction_count=2, .end={.kind=NIR_BRANCH, .value=10,
         .next={1,swap,3}, .otherwise={2,finish,2}}},
        {.parameter_types=types, .parameter_count=2, .instructions=&equal,
         .instruction_count=1, .end={.kind=NIR_BRANCH, .value=8,
         .next={3,second,1}, .otherwise={4,NULL,0}}},
        {.parameter_types=types, .parameter_count=1, .end={.kind=NIR_RETURN,.value=6}},
        {.end={.kind=NIR_RETURN,.value=2}}
    };
    if (argc == 3 && strcmp(argv[1], "calls") == 0) {
        emit_calls(argv[2]);
        return 0;
    }
    if (argc > 1) {
        fn.blocks = blocks;
        fn.block_count = sizeof(blocks) / sizeof(blocks[0]);
    }
    NirProgram program = {&fn, 1};
    uint8_t *bytes;
    size_t len;
    assert(nir_x86_emit(&program, 0, &bytes, &len, NULL));
    for (size_t i = 0; i < len; ++i)
        printf(".byte %u\n", (unsigned)bytes[i]);
    free(bytes);
    return 0;
}
