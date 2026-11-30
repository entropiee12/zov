#include "native_x86.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

int main(void)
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
    NirProgram program = {&fn, 1};
    uint8_t *bytes;
    size_t len;
    assert(nir_x86_emit(&program, 0, &bytes, &len, NULL));
    for (size_t i = 0; i < len; ++i)
        printf(".byte %u\n", (unsigned)bytes[i]);
    free(bytes);
    return 0;
}
