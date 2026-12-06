/* SPDX-License-Identifier: GPL-3.0-only */
#include "native_lower.h"

typedef DA(NirBlock) BlockList;
typedef DA(NirInstruction) InstructionList;

typedef struct {
    const char *name;
    size_t value;
} LocalBinding;

typedef struct {
    const Program *program;
    const Decl *function;
    NirLowerError *error;
    BlockList blocks;
    LocalBinding *locals;
    size_t local_count;
} Lower;

static bool reject(Lower *lower, Span span, const char *message)
{
    if (lower->error)
        *lower->error = (NirLowerError){span, message};
    return false;
}

static bool is_i32(const Type *type)
{
    return type && type->kind == TY_I32;
}

static bool is_c_namespace(const Program *program, const char *name)
{
    for (size_t i = 0; i < program->decls.len; ++i) {
        const Decl *decl = program->decls.items[i];
        if (decl->kind == DL_USE && decl->u.use.is_c_header &&
            zstr_eq(decl->u.use.alias, name))
            return true;
    }
    return false;
}

/* Return a value only when every intermediate operation fits in i32. */
static bool constant_i32(const Expr *expr, int32_t *value)
{
    if (!expr || !is_i32(expr->type))
        return false;
    if (expr->kind == EX_INT && expr->u.ilit.v <= INT32_MAX) {
        *value = (int32_t)expr->u.ilit.v;
        return true;
    }
    if (expr->kind != EX_BINARY)
        return false;
    TokenKind op = expr->u.binary.op;
    if (op != TK_PLUS && op != TK_MINUS && op != TK_STAR)
        return false;
    int32_t lhs, rhs;
    if (!constant_i32(expr->u.binary.lhs, &lhs) ||
        !constant_i32(expr->u.binary.rhs, &rhs))
        return false;
    int64_t result = op == TK_PLUS ? (int64_t)lhs + rhs :
                     op == TK_MINUS ? (int64_t)lhs - rhs : (int64_t)lhs * rhs;
    if (result < INT32_MIN || result > INT32_MAX)
        return false;
    *value = (int32_t)result;
    return true;
}

static bool expression(Lower *lower, InstructionList *instructions,
                       const Expr *expr, NirType type, size_t *value)
{
    const Decl *fn = lower->function;
    NirInstruction ins = {0};
    ins.source = (NirSourceLocation){expr->span.file, expr->span.line, expr->span.col};
    if (!expr->type || expr->type->kind != (type == NIR_BOOL ? TY_BOOL : TY_I32))
        return reject(lower, expr->span, "unsupported native expression type");

    if (type == NIR_BOOL) {
        if (expr->kind != EX_BINARY ||
            (expr->u.binary.op != TK_LT && expr->u.binary.op != TK_EQ))
            return reject(lower, expr->span, "native conditions require an i32 comparison");
        ins.opcode = expr->u.binary.op == TK_LT ? NIR_LT_I32 : NIR_EQ_I32;
        ins.arg_count = 2;
        if (!expression(lower, instructions, expr->u.binary.lhs, NIR_I32, &ins.args[0]) ||
            !expression(lower, instructions, expr->u.binary.rhs, NIR_I32, &ins.args[1]))
            return false;
    } else if (constant_i32(expr, &ins.immediate)) {
        ins.opcode = NIR_CONST_I32;
    } else if (expr->kind == EX_BINARY &&
               (expr->u.binary.op == TK_PLUS ||
                expr->u.binary.op == TK_MINUS ||
                expr->u.binary.op == TK_STAR)) {
        ins.opcode = expr->u.binary.op == TK_PLUS ? NIR_ADD_I32 :
                     expr->u.binary.op == TK_MINUS ? NIR_SUB_I32 : NIR_MUL_I32;
        ins.arg_count = 2;
        if (!expression(lower, instructions, expr->u.binary.lhs, NIR_I32,
                        &ins.args[0]) ||
            !expression(lower, instructions, expr->u.binary.rhs, NIR_I32,
                        &ins.args[1]))
            return false;
    } else if (expr->kind == EX_IDENT) {
        for (size_t i = lower->local_count; i > 0; --i)
            if (zstr_eq(lower->locals[i - 1].name, expr->u.ident)) {
                *value = lower->locals[i - 1].value;
                return true;
            }
        for (size_t i = 0; i < fn->u.fn.params.len; ++i)
            if (zstr_eq(fn->u.fn.params.items[i].name, expr->u.ident)) {
                *value = i;
                return true;
            }
        return reject(lower, expr->span, "native value must be a function parameter");
    } else if (expr->kind == EX_CALL) {
        const Expr *callee = expr->u.call.callee;
        if (expr->method_call || expr->u.call.args.len > NIR_MAX_ARGS)
            return reject(lower, expr->span, "unsupported native call");
        if (callee->kind == EX_NS_IDENT &&
            is_c_namespace(lower->program, callee->u.nident.ns)) {
            if (!expr->ffi_call || expr->ffi_variadic ||
                expr->ffi_param_count != expr->u.call.args.len ||
                !is_i32(expr->type))
                return reject(lower, expr->span,
                              "native C calls require a fixed i32 signature");
            for (size_t i = 0; i < expr->ffi_param_count; ++i)
                if (!is_i32(expr->ffi_params[i]))
                    return reject(lower, expr->span,
                                  "native C parameters must be i32");
            ins.opcode = NIR_CALL;
            ins.external_name = callee->u.nident.name;
        } else {
            if (callee->kind != EX_IDENT)
                return reject(lower, expr->span, "unsupported native call");
            size_t index = 0;
            bool found = false;
            for (size_t i = 0; i < lower->program->decls.len; ++i) {
                const Decl *target = lower->program->decls.items[i];
                if (target->kind != DL_FN)
                    continue;
                if (zstr_eq(target->u.fn.name, callee->u.ident)) {
                    found = true;
                    break;
                }
                ++index;
            }
            if (!found)
                return reject(lower, expr->span,
                              "native calls require a local or C function");
            ins.opcode = NIR_CALL;
            ins.callee = index;
        }
        ins.arg_count = expr->u.call.args.len;
        for (size_t i = 0; i < ins.arg_count; ++i)
            if (!expression(lower, instructions, expr->u.call.args.items[i], NIR_I32, &ins.args[i]))
                return false;
    } else {
        return reject(lower, expr->span, "unsupported native expression or unproven i32 arithmetic");
    }
    *value = fn->u.fn.params.len + instructions->len;
    da_push(instructions, ins);
    return true;
}

static bool statement(Lower *lower, const Stmt *stmt, size_t *index);

static bool body(Lower *lower, const Block *block, Span span, size_t *index)
{
    if (!block || block->stmts.len != 1)
        return reject(lower, span, "native blocks require one return or terminal conditional");
    return statement(lower, block->stmts.items[0], index);
}

/* Keep straight-line immutable locals in the same block so their values stay
 * available in the existing block-local value numbering scheme. */
static int linear_body(Lower *lower, const Block *source, Span span,
                       size_t *index)
{
    if (!source || source->stmts.len < 2 ||
        source->stmts.items[source->stmts.len - 1]->kind != ST_RETURN)
        return 0;
    size_t local_count = source->stmts.len - 1;
    for (size_t i = 0; i < local_count; ++i) {
        const Stmt *stmt = source->stmts.items[i];
        if (stmt->kind != ST_LET || stmt->u.let.mut || !stmt->u.let.init ||
            !is_i32(stmt->u.let.ty))
            return 0;
    }
    const Stmt *ret = source->stmts.items[source->stmts.len - 1];
    if (!ret->u.ret)
        return 0;

    NirBlock block = {0};
    InstructionList instructions = {0};
    LocalBinding *locals = calloc(local_count, sizeof(*locals));
    if (!locals) {
        reject(lower, span, "out of memory lowering native locals");
        return -1;
    }
    size_t saved_local_count = lower->local_count;
    LocalBinding *saved_locals = lower->locals;
    lower->locals = locals;
    lower->local_count = 0;
    *index = lower->blocks.len;
    da_push(&lower->blocks, block);

    for (size_t i = 0; i < local_count; ++i) {
        const Stmt *stmt = source->stmts.items[i];
        size_t value;
        if (!expression(lower, &instructions, stmt->u.let.init, NIR_I32, &value))
            goto failure;
        locals[lower->local_count++] = (LocalBinding){stmt->u.let.name, value};
    }
    block.end.kind = NIR_RETURN;
    if (!expression(lower, &instructions, ret->u.ret, NIR_I32, &block.end.value))
        goto failure;
    block.instructions = instructions.items;
    block.instruction_count = instructions.len;
    lower->blocks.items[*index] = block;
    lower->locals = saved_locals;
    lower->local_count = saved_local_count;
    free(locals);
    return 1;

failure:
    free(instructions.items);
    lower->locals = saved_locals;
    lower->local_count = saved_local_count;
    free(locals);
    return -1;
}

static bool statement(Lower *lower, const Stmt *stmt, size_t *index)
{
    if (stmt->kind == ST_BLOCK)
        return body(lower, stmt->u.block, stmt->span, index);

    NirBlock block = {0};
    InstructionList instructions = {0};
    *index = lower->blocks.len;
    da_push(&lower->blocks, block);
    if (stmt->kind == ST_RETURN && stmt->u.ret) {
        block.end.kind = NIR_RETURN;
        if (!expression(lower, &instructions, stmt->u.ret, NIR_I32, &block.end.value))
            goto failure;
    } else if (stmt->kind == ST_IF && stmt->u.iff.else_stmt) {
        block.end.kind = NIR_BRANCH;
        block.end.source = (NirSourceLocation){stmt->span.file, stmt->span.line,
                                               stmt->span.col};
        if (!expression(lower, &instructions, stmt->u.iff.cond, NIR_BOOL, &block.end.value) ||
            !body(lower, stmt->u.iff.then_blk, stmt->span, &block.end.next.target) ||
            !statement(lower, stmt->u.iff.else_stmt, &block.end.otherwise.target))
            goto failure;
    } else {
        reject(lower, stmt->span, "native lowering requires a return or an if with an else");
        goto failure;
    }
    block.instructions = instructions.items;
    block.instruction_count = instructions.len;
    lower->blocks.items[*index] = block;
    return true;

failure:
    free(instructions.items);
    return false;
}

static void free_blocks(const NirBlock *blocks, size_t count)
{
    for (size_t i = 0; i < count; ++i)
        free((void *)blocks[i].instructions);
    free((void *)blocks);
}

void nir_lower_free(NirProgram *program)
{
    for (size_t i = 0; i < program->function_count; ++i) {
        free((void *)program->functions[i].name);
        free_blocks(program->functions[i].blocks, program->functions[i].block_count);
    }
    free((void *)program->functions);
    *program = (NirProgram){0};
}

bool nir_lower_checked(const Program *program, NirProgram *out, NirLowerError *error)
{
    Lower lower = {.program = program, .error = error};
    DA(NirFunction) functions = {0};
    *out = (NirProgram){0};
    if (error)
        *error = (NirLowerError){0};
    if (program->freestanding)
        return reject(&lower, (Span){0}, "native lowering requires hosted mode");

    for (size_t i = 0; i < program->decls.len; ++i) {
        const Decl *fn = program->decls.items[i];
        if (fn->kind == DL_USE && fn->u.use.is_c_header)
            continue;
        /* Semantic checking supplies this declaration even in scalar-only
         * programs. A user-declared type still needs native lowering. */
        if (fn->kind == DL_TYPE && !fn->span.file &&
            zstr_eq(fn->u.type.name, "String"))
            continue;
        lower.function = fn;
        if (fn->kind != DL_FN || fn->modname || fn->u.fn.recv ||
            fn->u.fn.tparams.len || !is_i32(fn->u.fn.ret) ||
            fn->u.fn.params.len > NIR_MAX_ARGS) {
            reject(&lower, fn->span, "native lowering requires local i32 functions");
            goto failure;
        }
        for (size_t j = 0; j < fn->u.fn.params.len; ++j)
            if (!is_i32(fn->u.fn.params.items[j].ty)) {
                reject(&lower, fn->u.fn.params.items[j].span, "native parameters must be i32");
                goto failure;
            }
        size_t entry;
        int linear = linear_body(&lower, fn->u.fn.body, fn->span, &entry);
        if (linear < 0 || (linear == 0 && !body(&lower, fn->u.fn.body,
                                                fn->span, &entry)))
            goto failure;
        size_t name_size = strlen(fn->u.fn.name) + 1;
        char *name = malloc(name_size);
        if (!name) {
            reject(&lower, fn->span, "out of memory copying native function name");
            goto failure;
        }
        memcpy(name, fn->u.fn.name, name_size);
        NirFunction function = {
            .parameter_count = fn->u.fn.params.len,
            .blocks = lower.blocks.items,
            .block_count = lower.blocks.len,
            .name = name,
            .exported = fn->exported != 0,
            .source = {fn->span.file, fn->span.line, fn->span.col},
        };
        da_push(&functions, function);
        lower.blocks = (BlockList){0};
    }
    *out = (NirProgram){functions.items, functions.len};
    NirError ir_error;
    if (!nir_verify(out, &ir_error)) {
        nir_lower_free(out);
        return reject(&lower, (Span){0}, ir_error.message);
    }
    return true;

failure:
    free_blocks(lower.blocks.items, lower.blocks.len);
    *out = (NirProgram){functions.items, functions.len};
    nir_lower_free(out);
    return false;
}
