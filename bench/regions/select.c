/* SPDX-License-Identifier: GPL-3.0-only */
/* Standalone compiler probe. Emit only a complete, verified, copy-only
 * plan. The ordinary compiled function stays available on every path. */
#include "borrow.h"
#include "native_lower.h"
#include "parser.h"
#include "sema.h"

static bool plan(const Program *p, const Decl *fn, NirBlock *block, size_t *slots)
{
    if (fn->u.fn.params.len != 2 || !nir_lower_storage(p, fn, block, slots))
        return false;
    NirFunction f = {.parameter_count = 2, .local_count = *slots,
                     .blocks = block, .block_count = 1};
    NirProgram ir = {.functions = &f, .function_count = 1};
    bool ok = nir_verify(&ir, NULL) && block->end.kind == NIR_RETURN;
    for (size_t i = 0; ok && i < block->instruction_count; ++i) {
        const NirInstruction *ins = &block->instructions[i];
        /* The fixture needs only parameter stores and subsequent loads. */
        ok = (ins->opcode == NIR_STORE_LOCAL_I32 && ins->args[0] < 2) ||
             ins->opcode == NIR_LOAD_LOCAL_I32;
    }
    if (!ok)
        free((void *)block->instructions);
    return ok;
}

int main(void)
{
    char source[4096];
    size_t n = fread(source, 1, sizeof(source), stdin);
    if (!n || n == sizeof(source) || ferror(stdin))
        return 1;
    source[n] = 0;
    Program p = {0};
    parse_program(source, "probe.zov", &p);
    sema_check(&p, 0);
    borrow_check(&p);
    unsigned accepted = 0, rejected = 0;
    for (size_t i = 0; i < p.decls.len; ++i) {
        const Decl *fn = p.decls.items[i];
        if (fn->kind != DL_FN)
            continue;
        NirBlock block;
        size_t slots;
        if (!zstr_eq(fn->u.fn.name, "probe")) {
            if (nir_lower_storage(&p, fn, &block, &slots))
                return 2;
            ++rejected;
            continue;
        }
        p.freestanding = 1;
        if (plan(&p, fn, &block, &slots))
            return 3;
        p.freestanding = 0;
        if (!plan(&p, fn, &block, &slots)) {
            puts("return zov_probe(a, b);");
            continue;
        }
        ++accepted;
        printf("if (%zuu > CAP || r->top > CAP - %zuu) return zov_probe(a, b);\n",
               slots, slots);
        printf("size_t mark = r->top; r->top += %zu;\n", slots);
        puts("int32_t v0 = a, v1 = b;");
        for (size_t j = 0; j < block.instruction_count; ++j) {
            const NirInstruction *ins = &block.instructions[j];
            printf("int32_t v%zu = ", 2 + slots + j);
            if (ins->opcode == NIR_STORE_LOCAL_I32)
                printf("r->cells[mark + %zu] = v%zu", ins->local_index, ins->args[0]);
            else
                printf("r->cells[mark + %zu]", ins->local_index);
            printf("; (void)v%zu;\n", 2 + slots + j);
        }
        printf("r->top = mark; return v%zu;\n", block.end.value);
        free((void *)block.instructions);
    }
    return accepted == 1 && rejected == 5 ? 0 : 4;
}
