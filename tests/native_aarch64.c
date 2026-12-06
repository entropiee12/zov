/* SPDX-License-Identifier: GPL-3.0-only */
#include "native_aarch64.h"

#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static uint32_t word_at(const uint8_t *bytes, size_t offset)
{
    return (uint32_t)bytes[offset] | ((uint32_t)bytes[offset + 1] << 8) |
           ((uint32_t)bytes[offset + 2] << 16) |
           ((uint32_t)bytes[offset + 3] << 24);
}

int main(void)
{
    const NirInstruction instructions[] = {
        {.opcode=NIR_CONST_I32, .immediate=17},
        {.opcode=NIR_ADD_I32, .args={0, 1}, .arg_count=2},
        {.opcode=NIR_CALL, .external_name="abs", .args={2}, .arg_count=1},
    };
    const NirBlock blocks[] = {
        {.instructions=instructions, .instruction_count=3,
         .end={.kind=NIR_RETURN, .value=3}},
        {.end={.kind=NIR_RETURN, .value=0}},
    };
    const NirFunction functions[] = {
        {.parameter_count=1, .blocks=&blocks[0], .block_count=1,
         .name="main", .exported=true},
        {.parameter_count=1, .blocks=&blocks[1], .block_count=1, .name="helper"},
    };
    const NirProgram program = {functions, 2};
    uint8_t *bytes = NULL;
    size_t length = 0, relocation_count = 0;
    NirNativeFunction *layout = NULL;
    NirNativeRelocation *relocations = NULL;

    assert(nir_aarch64_emit_program_with_relocations(
        &program, &bytes, &length, &layout, &relocations,
        &relocation_count, NULL));
    assert(length == layout[1].offset + layout[1].length);
    assert(relocation_count == 1);
    assert(relocations[0].offset + 4 <= length);
    assert(strcmp(relocations[0].symbol, "abs") == 0);
    assert(word_at(bytes, relocations[0].offset) == 0x94000000u);

    /* Prologue, argument spill, then MOVZ W0, #17. */
    assert(word_at(bytes, 0) == 0xa9bf7bfdu);
    assert(word_at(bytes, 4) == 0x910003fdu);
    assert(word_at(bytes, 12) == 0xb90003e0u);
    assert(word_at(bytes, 16) == 0x52800220u);

    free(relocations);
    free(layout);
    free(bytes);
    return 0;
}
