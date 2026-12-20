/* SPDX-License-Identifier: GPL-3.0-only */
#include "native_lower.h"

typedef DA(NirBlock) BlockList;
typedef DA(NirInstruction) InstructionList;

typedef struct {
    const char *name;
    size_t value;
    size_t slot;
    bool mutable;
} LocalBinding;

typedef struct {
    const Program *program;
    const Decl *function;
    NirLowerError *error;
    BlockList blocks;
    LocalBinding *locals;
    size_t local_count;
    size_t frame_local_count;
    size_t next_mutable_slot;
    bool use_local_slots;
    const Stmt *array;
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

static const Decl *find_function_symbol(const Program *program,
                                        const char *symbol)
{
    for (size_t i = 0; i < program->decls.len; ++i) {
        const Decl *decl = program->decls.items[i];
        if (decl->kind != DL_FN)
            continue;
        const char *registered = decl->regname ? decl->regname
                                                : decl->u.fn.name;
        if (zstr_eq(registered, symbol))
            return decl;
    }
    return NULL;
}

/* A private slice reader is inline-only in the scalar native subset. Its
 * complete effect is one checked load, possibly through forwarding calls.
 * The depth limit also rejects cycles without needing a call graph. */
static const Decl *direct_reader(const Program *program, const Expr *call)
{
    if (call->kind != EX_CALL || call->ffi_call || call->method_call ||
        call->u.call.args.len != 1 || call->u.call.callee->kind != EX_IDENT)
        return NULL;
    const Expr *id = call->u.call.callee;
    const Decl *target = find_function_symbol(program, id->u.ident);
    return target && target->span.start && target->span.start == id->resolved_decl.start
           ? target : NULL;
}

static bool reader_index(const Program *program, const Decl *fn,
                         unsigned depth, uint64_t *index)
{
    if (!fn || depth >= 4 || fn->exported || fn->modname || fn->u.fn.recv ||
        fn->u.fn.tparams.len || fn->u.fn.params.len != 1 ||
        !is_i32(fn->u.fn.ret) || !fn->u.fn.body ||
        fn->u.fn.body->stmts.len != 1 || zstr_eq(fn->u.fn.name, "main"))
        return false;
    const Param *param = &fn->u.fn.params.items[0];
    const Stmt *ret = fn->u.fn.body->stmts.items[0];
    if (param->ty->kind != TY_SLICE || !is_i32(param->ty->base) ||
        ret->kind != ST_RETURN || !ret->u.ret || !param->span.start)
        return false;
    const Expr *e = ret->u.ret;
    const Expr *base;
    if (e->kind == EX_INDEX && e->u.index.index->kind == EX_INT) {
        *index = e->u.index.index->u.ilit.v;
        base = e->u.index.base;
    } else {
        const Decl *callee = direct_reader(program, e);
        if (!reader_index(program, callee, depth + 1, index))
            return false;
        base = e->u.call.args.items[0];
    }
    return base->kind == EX_IDENT && base->resolved_decl.start == param->span.start;
}

static bool inline_reader(const Program *program, const Decl *fn)
{
    uint64_t index;
    return reader_index(program, fn, 0, &index);
}

static bool array_slot(const Lower *lower, const Expr *expr, size_t *slot)
{
    const Expr *base;
    uint64_t index;
    if (expr->kind == EX_INDEX && expr->u.index.index->kind == EX_INT) {
        base = expr->u.index.base;
        index = expr->u.index.index->u.ilit.v;
    } else {
        const Decl *target = direct_reader(lower->program, expr);
        if (!reader_index(lower->program, target, 0, &index))
            return false;
        const Expr *slice = expr->u.call.args.items[0];
        if (slice->kind != EX_SLICE)
            return false;
        const Expr *start = slice->u.slice.start;
        const Expr *end = slice->u.slice.end;
        if ((start && start->kind != EX_INT) || (end && end->kind != EX_INT))
            return false;
        uint64_t lo = start ? start->u.ilit.v : 0;
        uint64_t hi = end ? end->u.ilit.v : lower->frame_local_count;
        if (hi > lower->frame_local_count || lo > hi || index >= hi - lo)
            return false;
        base = slice->u.slice.base;
        index += lo;
    }
    if (base->kind != EX_IDENT || base->resolved_decl.start != lower->array->span.start ||
        index >= lower->frame_local_count)
        return false;
    *slot = (size_t)index;
    return true;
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

    if (lower->array && (expr->kind == EX_INDEX || expr->kind == EX_CALL)) {
        if (!array_slot(lower, expr, &ins.local_index))
            return false;
        ins.opcode = NIR_LOAD_LOCAL_I32;
    } else if (type == NIR_BOOL) {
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
                if (lower->use_local_slots) {
                    ins.opcode = NIR_LOAD_LOCAL_I32;
                    ins.local_index = lower->locals[i - 1].slot;
                    *value = fn->u.fn.params.len + lower->frame_local_count +
                             instructions->len;
                    da_push(instructions, ins);
                    return true;
                }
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
            const Decl *target = find_function_symbol(lower->program,
                                                      callee->u.ident);
            if (!target)
                return reject(lower, expr->span,
                              "native calls require a local or C function");
            ins.opcode = NIR_CALL;
            if (inline_reader(lower->program, target))
                return reject(lower, expr->span, "native slice reader requires a proven local array");
            if (target->modname) {
                if (target->u.fn.recv || target->u.fn.tparams.len ||
                    !is_i32(target->u.fn.ret) ||
                    target->u.fn.params.len != expr->u.call.args.len)
                    return reject(lower, expr->span,
                                  "native Zov module calls require a fixed i32 signature");
                for (size_t i = 0; i < target->u.fn.params.len; ++i)
                    if (!is_i32(target->u.fn.params.items[i].ty))
                        return reject(lower, expr->span,
                                      "native Zov module parameters must be i32");
                ins.external_name = target->regname;
            } else {
                size_t index = 0;
                for (size_t i = 0; i < lower->program->decls.len; ++i) {
                    const Decl *prior = lower->program->decls.items[i];
                    if (prior == target)
                        break;
                    if (prior->kind == DL_FN && !prior->modname &&
                        !inline_reader(lower->program, prior))
                        ++index;
                }
                ins.callee = index;
            }
        }
        ins.arg_count = expr->u.call.args.len;
        for (size_t i = 0; i < ins.arg_count; ++i)
            if (!expression(lower, instructions, expr->u.call.args.items[i], NIR_I32, &ins.args[i]))
                return false;
    } else {
        return reject(lower, expr->span, "unsupported native expression or unproven i32 arithmetic");
    }
    *value = fn->u.fn.params.len + lower->frame_local_count + instructions->len;
    da_push(instructions, ins);
    return true;
}

enum { STORAGE_SLOTS = 64, STORAGE_INSTRUCTIONS = 192 };

/* Both bounded storage paths permit only plain parameter or literal
 * initializers. Store each element once in its own verified local slot. */
static bool init_array_slots(Lower *lower, InstructionList *list,
                             const Stmt *array, size_t offset)
{
    const Expr *init = array->u.let.init;
    if (!init || init->kind != EX_ARR_LIT ||
        init->u.elems.len != array->u.let.ty->count)
        return false;
    for (size_t i = 0; i < init->u.elems.len; ++i) {
        const Expr *elem = init->u.elems.items[i];
        NirInstruction store = {.opcode = NIR_STORE_LOCAL_I32, .local_index = offset + i,
                                .arg_count = 1,
                                .source = {elem->span.file, elem->span.line, elem->span.col}};
        if ((elem->kind != EX_IDENT && elem->kind != EX_INT) ||
            !expression(lower, list, elem, NIR_I32, &store.args[0]))
            return false;
        da_push(list, store);
    }
    return true;
}

/* Native IR has no pointer ABI. Represent the two disjoint local arrays
 * with disjoint slot ranges. Bound unrolling to the storage pass budget,
 * and only accept a constant-index read from the destination afterwards. */
static bool lower_array_copy(Lower *lower, const Block *body)
{
    if (!body || body->stmts.len != 4)
        return false;
    const Stmt *loop = body->stmts.items[2];
    const Stmt *ret = body->stmts.items[3];
    const ArrayCopyProof *copy = loop->kind == ST_FOR_RANGE ? loop->u.forr.copy : NULL;
    if (!copy || copy->src != body->stmts.items[0] || copy->dst != body->stmts.items[1] ||
        ret->kind != ST_RETURN || !ret->u.ret || ret->u.ret->kind != EX_INDEX)
        return false;
    size_t n = copy->src->u.let.ty->count;
    size_t m = copy->dst->u.let.ty->count;
    const Expr *base = ret->u.ret->u.index.base;
    const Expr *index = ret->u.ret->u.index.index;
    if (n > STORAGE_SLOTS || m > STORAGE_SLOTS - n || copy->begin >= copy->end ||
        copy->end > n || copy->end > m || base->kind != EX_IDENT ||
        base->resolved_decl.start != copy->dst->span.start ||
        index->kind != EX_INT || index->u.ilit.v >= m)
        return false;

    Lower scratch = {.program = lower->program, .function = lower->function,
                     .frame_local_count = n + m};
    InstructionList list = {0};
    if (!init_array_slots(&scratch, &list, copy->src, 0) ||
        !init_array_slots(&scratch, &list, copy->dst, n) ||
        list.len + 2 * (copy->end - copy->begin) + 1 > STORAGE_INSTRUCTIONS) {
        free(list.items);
        return false;
    }
    size_t values = lower->function->u.fn.params.len + n + m;
    NirSourceLocation loc = {loop->span.file, loop->span.line, loop->span.col};
    for (size_t i = copy->begin; i < copy->end; ++i) {
        NirInstruction load = {.opcode = NIR_LOAD_LOCAL_I32, .local_index = i, .source = loc};
        NirInstruction store = {.opcode = NIR_STORE_LOCAL_I32, .local_index = n + i,
                                .arg_count = 1, .args = {values + list.len}, .source = loc};
        da_push(&list, load);
        da_push(&list, store);
    }
    NirInstruction result = {.opcode = NIR_LOAD_LOCAL_I32,
                             .local_index = n + (size_t)index->u.ilit.v,
                             .source = {ret->span.file, ret->span.line, ret->span.col}};
    da_push(&list, result);
    NirBlock block = {.instructions = list.items, .instruction_count = list.len,
                      .end = {.kind = NIR_RETURN, .value = values + list.len - 1,
                              .source = result.source}};
    lower->frame_local_count = n + m;
    da_push(&lower->blocks, block);
    return true;
}

/* Prove all uses before publishing any IR. Only immutable copies can be
 * initializers. Neither owner cleanup nor an allocator hook can be hidden
 * in this shape. The instruction budget includes stores and loads at O0. */
bool nir_lower_storage(const Program *program, const Decl *fn,
                       NirBlock *block, size_t *slots)
{
    const Block *body = fn->u.fn.body;
    if (program->freestanding || fn->modname || fn->u.fn.recv ||
        fn->u.fn.tparams.len || fn->u.fn.params.len > NIR_MAX_ARGS ||
        !is_i32(fn->u.fn.ret) || !body || body->stmts.len != 2)
        return false;
    const Stmt *array = body->stmts.items[0];
    const Stmt *ret = body->stmts.items[1];
    if (array->kind != ST_LET || array->u.let.mut || !array->span.start ||
        ret->kind != ST_RETURN || !ret->u.ret)
        return false;
    const Type *ty = array->u.let.ty;
    if (!ty || ty->kind != TY_ARRAY || !is_i32(ty->base) ||
        !ty->count || ty->count > STORAGE_SLOTS)
        return false;
    for (size_t i = 0; i < fn->u.fn.params.len; ++i)
        if (!is_i32(fn->u.fn.params.items[i].ty))
            return false;

    Lower lower = {.program = program, .function = fn, .frame_local_count = ty->count};
    InstructionList list = {0};
    if (!init_array_slots(&lower, &list, array, 0))
        goto fallback;
    lower.array = array;
    NirTerminator end = {.kind = NIR_RETURN,
                         .source = {ret->span.file, ret->span.line, ret->span.col}};
    if (!expression(&lower, &list, ret->u.ret, NIR_I32, &end.value)
        || list.len > STORAGE_INSTRUCTIONS)
        goto fallback;
    *block = (NirBlock){.instructions = list.items, .instruction_count = list.len, .end = end};
    *slots = ty->count;
    return true;

fallback:
    free(list.items);
    return false;
}

static bool statement(Lower *lower, const Stmt *stmt, size_t *index);

static bool body(Lower *lower, const Block *block, Span span, size_t *index)
{
    if (!block)
        return reject(lower, span, "native blocks require one return or terminal conditional");
    if (block->stmts.len == 1)
        return statement(lower, block->stmts.items[0], index);

    /* Standard-library scalar helpers commonly spell a two-way return as
    * `if (cond) { return a; }; return b;`. Lower that shape directly. */
    if (block->stmts.len == 2) {
        const Stmt *conditional = block->stmts.items[0];
        const Stmt *fallback = block->stmts.items[1];
        if (conditional->kind == ST_IF && !conditional->u.iff.else_stmt &&
            conditional->u.iff.then_blk &&
            conditional->u.iff.then_blk->stmts.len == 1 &&
            conditional->u.iff.then_blk->stmts.items[0]->kind == ST_RETURN &&
            fallback->kind == ST_RETURN) {
            NirBlock branch = {0};
            InstructionList instructions = {0};
            *index = lower->blocks.len;
            da_push(&lower->blocks, branch);
            branch.end.kind = NIR_BRANCH;
            branch.end.source = (NirSourceLocation){conditional->span.file,
                                                    conditional->span.line, conditional->span.col};
            if (!expression(lower, &instructions, conditional->u.iff.cond,
                            NIR_BOOL, &branch.end.value) ||
                !body(lower, conditional->u.iff.then_blk, conditional->span,
                      &branch.end.next.target) ||
                !statement(lower, fallback, &branch.end.otherwise.target)) {
                free(instructions.items);
                return false;
            }
            branch.instructions = instructions.items;
            branch.instruction_count = instructions.len;
            lower->blocks.items[*index] = branch;
            return true;
        }
    }
    return reject(lower, span,
                  "native blocks require one return, terminal conditional, or simple if/return");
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
        locals[lower->local_count++] = (LocalBinding){
            .name = stmt->u.let.name, .value = value
        };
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

typedef struct {
    size_t index;
    InstructionList instructions;
} BlockBuilder;

static BlockBuilder new_block(Lower *lower)
{
    BlockBuilder builder = {.index = lower->blocks.len};
    da_push(&lower->blocks, (NirBlock){0});
    return builder;
}

static void finish_block(Lower *lower, BlockBuilder *builder)
{
    NirBlock block = lower->blocks.items[builder->index];
    block.instructions = builder->instructions.items;
    block.instruction_count = builder->instructions.len;
    lower->blocks.items[builder->index] = block;
    builder->instructions = (InstructionList){0};
}

static bool push_binding(Lower *lower, const char *name, size_t value,
                         bool mutable, size_t slot)
{
    LocalBinding *bindings = realloc(lower->locals,
                                     (lower->local_count + 1) * sizeof(*bindings));
    if (!bindings)
        return false;
    lower->locals = bindings;
    lower->locals[lower->local_count++] = (LocalBinding){
        .name = name, .value = value, .slot = slot, .mutable = mutable
    };
    return true;
}

static bool store_local(Lower *lower, BlockBuilder *builder, size_t slot,
                        size_t value, Span span)
{
    NirInstruction ins = {0};
    ins.opcode = NIR_STORE_LOCAL_I32;
    ins.local_index = slot;
    ins.args[0] = value;
    ins.arg_count = 1;
    ins.source = (NirSourceLocation){span.file, span.line, span.col};
    da_push(&builder->instructions, ins);
    (void)lower;
    return true;
}

static bool lower_statements(Lower *lower, Stmt *const *statements,
                             size_t statement_count, BlockBuilder *builder,
                             bool *terminated, Span span);

static bool lower_mutable_statement(Lower *lower, const Stmt *stmt,
                                    BlockBuilder *builder, bool *terminated)
{
    if (stmt->kind == ST_LET) {
        if (!stmt->u.let.init || !is_i32(stmt->u.let.ty))
            return reject(lower, stmt->span, "native locals must be initialized i32 values");
        size_t value;
        if (!expression(lower, &builder->instructions, stmt->u.let.init,
                        NIR_I32, &value))
            return false;
        size_t slot = lower->next_mutable_slot++;
        if (!store_local(lower, builder, slot, value, stmt->span))
            return false;
        if (!push_binding(lower, stmt->u.let.name, value,
                          stmt->u.let.mut != 0, slot))
            return reject(lower, stmt->span, "out of memory lowering native locals");
        return true;
    }
    if (stmt->kind == ST_EXPR && stmt->u.expr &&
        stmt->u.expr->kind == EX_ASSIGN) {
        const Expr *assign = stmt->u.expr;
        if (assign->comp_op || assign->u.assign.lhs->kind != EX_IDENT)
            return reject(lower, assign->span, "native locals support simple assignment only");
        LocalBinding *binding = NULL;
        for (size_t i = lower->local_count; i > 0; --i)
            if (zstr_eq(lower->locals[i - 1].name,
                        assign->u.assign.lhs->u.ident)) {
                binding = &lower->locals[i - 1];
                break;
            }
        if (!binding || !binding->mutable)
            return reject(lower, assign->span, "native assignment requires a mutable local");
        size_t value;
        if (!expression(lower, &builder->instructions, assign->u.assign.rhs,
                        NIR_I32, &value))
            return false;
        return store_local(lower, builder, binding->slot, value, assign->span);
    }
    if (stmt->kind == ST_RETURN && stmt->u.ret) {
        NirBlock block = lower->blocks.items[builder->index];
        block.end.kind = NIR_RETURN;
        if (!expression(lower, &builder->instructions, stmt->u.ret,
                        NIR_I32, &block.end.value))
            return false;
        lower->blocks.items[builder->index] = block;
        finish_block(lower, builder);
        *terminated = true;
        return true;
    }
    if (stmt->kind == ST_BLOCK)
        return lower_statements(lower, stmt->u.block->stmts.items,
                                stmt->u.block->stmts.len, builder,
                                terminated, stmt->span);
    if (stmt->kind == ST_IF && stmt->u.iff.then_blk) {
        NirBlock block = lower->blocks.items[builder->index];
        block.end.kind = NIR_BRANCH;
        block.end.source = (NirSourceLocation){stmt->span.file,
                                               stmt->span.line,
                                               stmt->span.col};
        if (!expression(lower, &builder->instructions, stmt->u.iff.cond,
                        NIR_BOOL, &block.end.value))
            return false;

        BlockBuilder then_builder = new_block(lower);
        BlockBuilder else_builder = {0};
        bool has_else = stmt->u.iff.else_stmt != NULL;
        if (has_else)
            else_builder = new_block(lower);
        BlockBuilder merge_builder = new_block(lower);
        block.end.next = (NirEdge){.target = then_builder.index};
        block.end.otherwise = (NirEdge){
            .target = has_else ? else_builder.index : merge_builder.index
        };
        lower->blocks.items[builder->index] = block;
        finish_block(lower, builder);

        bool then_terminated = false;
        if (!lower_statements(lower, stmt->u.iff.then_blk->stmts.items,
                              stmt->u.iff.then_blk->stmts.len,
                              &then_builder, &then_terminated, stmt->span))
            return false;
        if (!then_terminated) {
            NirBlock then_block = lower->blocks.items[then_builder.index];
            then_block.end.kind = NIR_JUMP;
            then_block.end.next.target = merge_builder.index;
            lower->blocks.items[then_builder.index] = then_block;
            finish_block(lower, &then_builder);
        }
        if (has_else) {
            bool else_terminated = false;
            if (stmt->u.iff.else_stmt->kind == ST_BLOCK) {
                const Block *else_block = stmt->u.iff.else_stmt->u.block;
                if (!lower_statements(lower, else_block->stmts.items,
                                      else_block->stmts.len, &else_builder,
                                      &else_terminated, stmt->span))
                    return false;
            } else {
                Stmt *one[] = {stmt->u.iff.else_stmt};
                if (!lower_statements(lower, one, 1, &else_builder,
                                      &else_terminated, stmt->span))
                    return false;
            }
            if (!else_terminated) {
                NirBlock else_block = lower->blocks.items[else_builder.index];
                else_block.end.kind = NIR_JUMP;
                else_block.end.next.target = merge_builder.index;
                lower->blocks.items[else_builder.index] = else_block;
                finish_block(lower, &else_builder);
            }
        }
        *builder = merge_builder;
        return true;
    }
    return reject(lower, stmt->span,
                  "native mutable-local lowering requires assignments, conditionals, and returns");
}

static bool lower_statements(Lower *lower, Stmt *const *statements,
                             size_t statement_count, BlockBuilder *builder,
                             bool *terminated, Span span)
{
    size_t saved_bindings = lower->local_count;
    *terminated = false;
    for (size_t i = 0; i < statement_count; ++i) {
        if (*terminated)
            return reject(lower, statements[i]->span,
                          "native lowering does not support statements after return");
        if (!lower_mutable_statement(lower, statements[i], builder, terminated))
            return false;
    }
    if (span.file)
        lower->local_count = saved_bindings;
    return true;
}

static size_t count_i32_locals(const Stmt *stmt)
{
    if (!stmt)
        return 0;
    size_t count = stmt->kind == ST_LET && is_i32(stmt->u.let.ty) ? 1 : 0;
    if (stmt->kind == ST_BLOCK) {
        for (size_t i = 0; i < stmt->u.block->stmts.len; ++i)
            count += count_i32_locals(stmt->u.block->stmts.items[i]);
    } else if (stmt->kind == ST_IF) {
        for (size_t i = 0; i < stmt->u.iff.then_blk->stmts.len; ++i)
            count += count_i32_locals(stmt->u.iff.then_blk->stmts.items[i]);
        count += count_i32_locals(stmt->u.iff.else_stmt);
    }
    return count;
}

static bool contains_mutable_local(const Stmt *stmt)
{
    if (!stmt)
        return false;
    if (stmt->kind == ST_LET)
        return stmt->u.let.mut && is_i32(stmt->u.let.ty);
    if (stmt->kind == ST_BLOCK) {
        for (size_t i = 0; i < stmt->u.block->stmts.len; ++i)
            if (contains_mutable_local(stmt->u.block->stmts.items[i]))
                return true;
    } else if (stmt->kind == ST_IF) {
        for (size_t i = 0; i < stmt->u.iff.then_blk->stmts.len; ++i)
            if (contains_mutable_local(stmt->u.iff.then_blk->stmts.items[i]))
                return true;
        return contains_mutable_local(stmt->u.iff.else_stmt);
    }
    return false;
}

static int mutable_body(Lower *lower, const Block *source, size_t *entry)
{
    if (!source)
        return 0;
    bool has_mutable = false;
    for (size_t i = 0; i < source->stmts.len; ++i)
        has_mutable |= contains_mutable_local(source->stmts.items[i]);
    if (!has_mutable)
        return 0;
    lower->frame_local_count = 0;
    for (size_t i = 0; i < source->stmts.len; ++i)
        lower->frame_local_count += count_i32_locals(source->stmts.items[i]);
    lower->use_local_slots = true;
    BlockBuilder builder = new_block(lower);
    *entry = builder.index;
    Stmt **items = (Stmt **)source->stmts.items;
    bool terminated = false;
    if (!lower_statements(lower, items, source->stmts.len, &builder,
                          &terminated, (Span){0})) {
        free(builder.instructions.items);
        lower->use_local_slots = false;
        return -1;
    }
    if (!terminated) {
        free(builder.instructions.items);
        lower->use_local_slots = false;
        return reject(lower, lower->function->span,
                      "native function may finish without returning");
    }
    lower->use_local_slots = false;
    return 1;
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

    /* Keep local function indices stable. Zov module calls use object
     * relocations against their mangled symbols, so selected module
     * functions can follow the local functions in the NIR program. */
    for (int module_pass = 0; module_pass < 2; ++module_pass) {
        for (size_t i = 0; i < program->decls.len; ++i) {
            const Decl *fn = program->decls.items[i];
            if (fn->kind == DL_USE)
                continue;
            if (fn->kind != DL_FN) {
                if (fn->modname)
                    continue;
                /* Semantic checking supplies this declaration even in
                 * scalar-only programs. */
                if (fn->kind == DL_TYPE && !fn->span.file &&
                    zstr_eq(fn->u.type.name, "String"))
                    continue;
                reject(&lower, fn->span,
                       "native lowering requires local i32 functions");
                goto failure;
            }
            if ((fn->modname != NULL) != (module_pass != 0))
                continue;

            if (inline_reader(program, fn))
                continue;
            lower.function = fn;
            lower.local_count = 0;
            lower.frame_local_count = 0;
            lower.next_mutable_slot = 0;
            free(lower.locals);
            lower.locals = NULL;
            if (fn->u.fn.recv || fn->u.fn.tparams.len ||
                !is_i32(fn->u.fn.ret) ||
                fn->u.fn.params.len > NIR_MAX_ARGS) {
                if (module_pass)
                    continue;
                reject(&lower, fn->span,
                       "native lowering requires local i32 functions");
                goto failure;
            }
            int signature_supported = 1;
            for (size_t j = 0; j < fn->u.fn.params.len; ++j)
                if (!is_i32(fn->u.fn.params.items[j].ty)) {
                    signature_supported = 0;
                    if (!module_pass)
                        reject(&lower, fn->u.fn.params.items[j].span,
                               "native parameters must be i32");
                    break;
                }
            if (!signature_supported) {
                if (module_pass)
                    continue;
                goto failure;
            }

            size_t entry;
            NirBlock storage;
            bool placed = nir_lower_storage(program, fn, &storage, &lower.frame_local_count);
            if (placed)
                da_push(&lower.blocks, storage);
            else
                placed = lower_array_copy(&lower, fn->u.fn.body);
            int mutable = placed ? 0 : mutable_body(&lower, fn->u.fn.body, &entry);
            int linear = 0;
            if (!placed && mutable == 0)
                linear = linear_body(&lower, fn->u.fn.body, fn->span,
                                     &entry);
            bool lowered = mutable >= 0 && linear >= 0 &&
                           (placed || mutable != 0 || linear != 0 ||
                            body(&lower, fn->u.fn.body, fn->span, &entry));
            if (!lowered) {
                if (!module_pass)
                    goto failure;
                free(lower.locals);
                lower.locals = NULL;
                free_blocks(lower.blocks.items, lower.blocks.len);
                lower.blocks = (BlockList){0};
                if (error)
                    *error = (NirLowerError){0};
                continue;
            }

            const char *symbol = fn->modname ? fn->regname : fn->u.fn.name;
            size_t name_size = strlen(symbol) + 1;
            char *name = malloc(name_size);
            if (!name) {
                reject(&lower, fn->span,
                       "out of memory copying native function name");
                goto failure;
            }
            memcpy(name, symbol, name_size);
            NirFunction function = {
                .parameter_count = fn->u.fn.params.len,
                .local_count = lower.frame_local_count,
                .blocks = lower.blocks.items,
                .block_count = lower.blocks.len,
                .name = name,
                .exported = fn->exported != 0,
                .source = {fn->span.file, fn->span.line, fn->span.col},
            };
            da_push(&functions, function);
            lower.blocks = (BlockList){0};
            free(lower.locals);
            lower.locals = NULL;
        }
    }

    /* A referenced module function that could not be lowered must fail
     * before object generation, instead of surfacing as a linker error. */
    for (size_t f = 0; f < functions.len; ++f) {
        const NirFunction *function = &functions.items[f];
        for (size_t b = 0; b < function->block_count; ++b) {
            const NirBlock *block = &function->blocks[b];
            for (size_t i = 0; i < block->instruction_count; ++i) {
                const NirInstruction *ins = &block->instructions[i];
                if (ins->opcode != NIR_CALL || !ins->external_name)
                    continue;
                const Decl *target = find_function_symbol(
                    program, ins->external_name);
                if (!target || !target->modname)
                    continue;
                bool emitted = false;
                for (size_t j = 0; j < functions.len; ++j)
                    if (zstr_eq(functions.items[j].name,
                                ins->external_name))
                        emitted = true;
                if (!emitted) {
                    Span span = {.file = ins->source.file,
                                 .line = ins->source.line,
                                 .col = ins->source.column};
                    reject(&lower, span,
                           "native Zov module call targets a function outside the supported subset");
                    goto failure;
                }
            }
        }
    }
    *out = (NirProgram){functions.items, functions.len};
    NirError ir_error;
    if (!nir_verify(out, &ir_error)) {
        nir_lower_free(out);
        return reject(&lower, (Span){0}, ir_error.message);
    }
    return true;

failure:
    free(lower.locals);
    free_blocks(lower.blocks.items, lower.blocks.len);
    *out = (NirProgram){functions.items, functions.len};
    nir_lower_free(out);
    return false;
}
