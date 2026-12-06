#include "native_lower.h"
#include "native_x86.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void check_synthetic_type(void)
{
    Type i32 = {.kind = TY_I32};
    Expr constant = {.kind = EX_INT, .type = &i32, .u.ilit.v = 7};
    Stmt ret = {.kind = ST_RETURN, .u.ret = &constant};
    Stmt *stmts[] = {&ret};
    Block body = {.stmts = {.items = stmts, .len = 1}};
    Decl main = {.kind = DL_FN, .u.fn = {.name = "main", .ret = &i32, .body = &body}};
    Decl string = {.kind = DL_TYPE, .u.type.name = "String"};
    Decl *decls[] = {&main, &string};
    Program checked = {.decls = {.items = decls, .len = 2}};
    NirProgram ir = {0};
    assert(nir_lower_checked(&checked, &ir, NULL));
    assert(ir.function_count == 1 && strcmp(ir.functions[0].name, "main") == 0);
    nir_lower_free(&ir);

    string.span.file = "user.zov";
    assert(!nir_lower_checked(&checked, &ir, NULL));
    assert(ir.functions == NULL && ir.function_count == 0);
}

static void emit_calls(const char *symbol)
{
    const NirInstruction instructions[] = {
        {.opcode=NIR_CALL, .callee=0, .args={5,4,3,2,1,0}, .arg_count=6},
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
        {.parameter_count=6, .blocks=&blocks[1], .block_count=1},
        {.parameter_count=6, .blocks=&blocks[0], .block_count=1},
        {.blocks=&blocks[2], .block_count=1},
    };
    const NirProgram program = {functions, 3};
    uint8_t *bytes;
    size_t len;
    NirX86Function *layout;
    assert(nir_x86_emit_program(&program, &bytes, &len, &layout, NULL));
    assert(layout[0].offset == 0);
    for (size_t f = 1; f < program.function_count; ++f)
        assert(layout[f].offset == layout[f - 1].offset + layout[f - 1].length);
    assert(len == layout[2].offset + layout[2].length);

    uint8_t *relocatable;
    size_t relocatable_len, count;
    NirX86Call *calls;
    assert(nir_x86_emit_relocatable(&program, 1, &relocatable, &relocatable_len,
                                    &calls, &count, NULL));
    assert(count == 2 && relocatable_len == layout[1].length);
    for (size_t i = 0; i < count; ++i) {
        size_t field = layout[1].offset + calls[i].offset;
        assert(calls[i].offset > 0 && bytes[field - 1] == 0xe8);
        uint32_t encoded = 0;
        for (unsigned octet = 0; octet < 4; ++octet)
            encoded |= (uint32_t)bytes[field + octet] << (8 * octet);
        assert(encoded == (uint32_t)(layout[calls[i].callee].offset - (field + 4)));
    }
    free(relocatable);
    free(calls);

    /* The assembler only wraps prelinked bytes. It resolves no call targets. */
    for (size_t i = 0; i < len; ++i) {
        if (i == layout[1].offset)
            printf(".globl %s_call\n%s_call:\n", symbol, symbol);
        printf(".byte %u\n", (unsigned)bytes[i]);
    }
    free(layout);
    free(bytes);

    const NirProgram invalid = {NULL, 0};
    assert(!nir_x86_emit_program(&invalid, &bytes, &len, &layout, NULL));
    assert(bytes == NULL && layout == NULL && len == 0);
}

static void emit_windows_abi(void)
{
    const NirInstruction sum_instructions[] = {
        {.opcode=NIR_ADD_I32, .args={0,1}, .arg_count=2},
        {.opcode=NIR_ADD_I32, .args={6,2}, .arg_count=2},
        {.opcode=NIR_ADD_I32, .args={7,3}, .arg_count=2},
        {.opcode=NIR_ADD_I32, .args={8,4}, .arg_count=2},
        {.opcode=NIR_ADD_I32, .args={9,5}, .arg_count=2},
    };
    const NirInstruction call_instructions[] = {
        {.opcode=NIR_CONST_I32, .immediate=1},
        {.opcode=NIR_CONST_I32, .immediate=2},
        {.opcode=NIR_CONST_I32, .immediate=3},
        {.opcode=NIR_CONST_I32, .immediate=4},
        {.opcode=NIR_CONST_I32, .immediate=5},
        {.opcode=NIR_CONST_I32, .immediate=27},
        {.opcode=NIR_CALL, .callee=0, .args={0,1,2,3,4,5}, .arg_count=6},
    };
    const NirBlock blocks[] = {
        {.instructions=sum_instructions, .instruction_count=5,
         .end={.kind=NIR_RETURN, .value=10}},
        {.instructions=call_instructions, .instruction_count=7,
         .end={.kind=NIR_RETURN, .value=6}},
    };
    const NirFunction functions[] = {
        {.parameter_count=6, .blocks=&blocks[0], .block_count=1,
         .name="windows_sum_six", .exported=true},
        {.blocks=&blocks[1], .block_count=1,
         .name="windows_call_six", .exported=true},
    };
    const NirProgram program = {functions, 2};
    uint8_t *bytes;
    size_t length;
    NirX86Function *layout;
    NirX86Relocation *relocations;
    size_t relocation_count;
    assert(nir_x86_emit_program_for_abi(
        &program, NIR_X86_ABI_WINDOWS, &bytes, &length, &layout,
        &relocations, &relocation_count, NULL));
    assert(relocation_count == 0);
    for (size_t i = 0; i < program.function_count; ++i) {
        printf(".globl %s\n%s:\n", functions[i].name, functions[i].name);
        for (size_t j = 0; j < layout[i].length; ++j)
            printf(".byte %u\n", (unsigned)bytes[layout[i].offset + j]);
    }
    free(relocations);
    free(layout);
    free(bytes);
}

int main(int argc, char **argv)
{
    check_synthetic_type();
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
    if (argc == 2 && strcmp(argv[1], "windows") == 0) {
        emit_windows_abi();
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
