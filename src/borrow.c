/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 entropiee and contributors
 */

#include "borrow.h"
#include "diag.h"
#include "sema.h"

typedef struct BVar {
    Stmt *declaration;
    int cleanup_proven_origin;
    const char *name;
    Type *ty;
    int mut;
    int moved;
    int freed;      /* String.free() already released this owner */
    int maybe_moved;  /* moved on at least one branch, live on another */
    int maybe_freed;  /* freed on at least one branch, live on another */
    int maybe_fields; /* a field was moved/freed on only some paths */
    int is_param;
    int defer_used;
    int defer_cleanup_unknown;
    int defer_free; /* a deferred cleanup calls free() on this binding */
    /* Released owned fields: h.name.free() must poison later h.name uses
     * without poisoning unrelated fields. */
    const char *freed_fields[8];
    size_t nfreed_fields;
    const char *moved_fields[8];
    size_t nmoved_fields;
    int field_tracking_overflow;
} BVar;

enum { LOOP_LOAN_END = 1 << 28 };

typedef struct Loan {
    const char *holder; /* ref binding owning the loan */
    const char *root;  /* borrowed variable */
    const char *place; /* first-level field of root; NULL = whole binding */
    int exclusive;      /* &mut */
    int active;
    int last_use; /* statement position; dead once pos > last_use */
    Span origin;  /* source site where the loan was created */
} Loan;

typedef struct BranchOut BranchOut;

typedef struct LoopFrame {
    BVar *base;
    size_t nvars;
    struct LoopFrame *parent;
    BranchOut *breaks;
    size_t nbreaks;
    size_t break_cap;
} LoopFrame;

typedef struct Borrow {
    Program *prog;
    DA(BVar) vars;
    DA(Loan) loans;
    int pos;
    int scanning_defer;
    size_t cleanup_loop_base;
    int read_only; /* String operands of concat/print are borrowed, not moved */
    DA(struct UseRec) uses; /* pre-scanned last-use position per name */
    LoopFrame *loop_frame;
} Borrow;

typedef struct UseRec {
    const char *name;
    int pos;
} UseRec;

static void bfatal(const char *code, Span sp, const char *fmt, ...)
{
    char msg[1024];
    va_list ap;
    if (!diag_code_lookup(code))
        fatal("unknown diagnostic code '%s' emitted for: %s",
              code ? code : "(null)", fmt);
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    Diagnostic d;
    memset(&d, 0, sizeof(d));
    d.severity = DIAG_ERR;
    d.code = code;
    d.message = msg;
    d.primary.file = sp.file;
    d.primary.line = (int)sp.line;
    d.primary.col = (int)sp.col;
    d.primary.len = (int)(sp.end > sp.start ? sp.end - sp.start : 1);
    d.primary.src_ptr = sp.start;
    diag_emit(&d);
    exit(1);
}

static BVar *var_find(Borrow *b, const char *name)
{
    for (size_t i = b->vars.len; i > 0; i--)
        if (b->vars.items[i - 1].name == name)
            return &b->vars.items[i - 1];
    return NULL;
}

static BVar *var_add(Borrow *b, const char *name, Type *ty, int mut)
{
    BVar v;
    memset(&v, 0, sizeof(v));
    v.name = name;
    v.ty = ty;
    v.mut = mut;
    da_push(&b->vars, v);
    return &b->vars.items[b->vars.len - 1];
}

static int field_freed(BVar *v, const char *field)
{
    if (!v || !field)
        return 0;
    for (size_t i = 0; i < v->nfreed_fields; i++)
        if (v->freed_fields[i] == field)
            return 1;
    return 0;
}

static void mark_field_freed(BVar *v, const char *field)
{
    if (!v || !field || field_freed(v, field))
        return;
    if (v->nfreed_fields < sizeof(v->freed_fields) / sizeof(*v->freed_fields))
        v->freed_fields[v->nfreed_fields++] = field;
    else {
        v->field_tracking_overflow = 1;
        v->maybe_fields = 1;
    }
}

static void clear_freed_fields(BVar *v)
{
    if (v)
        v->nfreed_fields = 0;
}

static int field_moved(BVar *v, const char *field)
{
    if (!v || !field)
        return 0;
    for (size_t i = 0; i < v->nmoved_fields; i++)
        if (v->moved_fields[i] == field)
            return 1;
    return 0;
}

static void mark_field_moved(BVar *v, const char *field)
{
    if (!v || !field || field_moved(v, field))
        return;
    if (v->nmoved_fields < sizeof(v->moved_fields) / sizeof(*v->moved_fields))
        v->moved_fields[v->nmoved_fields++] = field;
    else {
        v->field_tracking_overflow = 1;
        v->maybe_fields = 1;
    }
}

static void clear_moved_fields(BVar *v)
{
    if (v)
        v->nmoved_fields = 0;
}

static void unmark_field_freed(BVar *v, const char *field)
{
    if (!v || !field)
        return;
    for (size_t i = 0; i < v->nfreed_fields; i++)
        if (v->freed_fields[i] == field) {
            v->freed_fields[i] = v->freed_fields[v->nfreed_fields - 1];
            v->nfreed_fields--;
            return;
        }
}

static void unmark_field_moved(BVar *v, const char *field)
{
    if (!v || !field)
        return;
    for (size_t i = 0; i < v->nmoved_fields; i++)
        if (v->moved_fields[i] == field) {
            v->moved_fields[i] = v->moved_fields[v->nmoved_fields - 1];
            v->nmoved_fields--;
            return;
        }
}

/* Outermost field of a place rooted at a binding: h.a.b -> "a". */
static const char *place_field_name(Expr *e)
{
    const char *field = NULL;
    while (e && (e->kind == EX_FIELD || e->kind == EX_INDEX)) {
        if (e->kind == EX_FIELD && e->u.field.name)
            field = e->u.field.name;
        e = e->kind == EX_FIELD ? e->u.field.base : e->u.index.base;
    }
    return field;
}

/* A first-level field loan does not conflict with a disjoint field of the
 * same binding.  A NULL place means "the whole binding" on either side, so
 * whole-value uses still conflict with every field loan. */
static int place_overlaps(const char *a, const char *b)
{
    return !a || !b || a == b;
}

static int place_shared(Borrow *b, const char *root, const char *place)
{
    int n = 0;
    for (size_t i = 0; i < b->loans.len; i++) {
        Loan *l = &b->loans.items[i];
        if (l->active && !l->exclusive && l->root == root
            && place_overlaps(l->place, place))
            n++;
    }
    return n;
}

static Loan *place_locked(Borrow *b, const char *root, const char *place)
{
    for (size_t i = 0; i < b->loans.len; i++) {
        Loan *l = &b->loans.items[i];
        if (l->active && l->exclusive && l->root == root
            && place_overlaps(l->place, place))
            return l;
    }
    return NULL;
}

static Loan *place_loan(Borrow *b, const char *root, const char *place)
{
    for (size_t i = 0; i < b->loans.len; i++) {
        Loan *l = &b->loans.items[i];
        if (l->active && l->root == root && place_overlaps(l->place, place))
            return l;
    }
    return NULL;
}

static int root_shared(Borrow *b, const char *root)
{
    return place_shared(b, root, NULL);
}

static Loan *root_locked(Borrow *b, const char *root)
{
    return place_locked(b, root, NULL);
}

static Loan *root_loan(Borrow *b, const char *root)
{
    return place_loan(b, root, NULL);
}

/* Linear types: resource structs, composites over resource fields, unions
 * carrying them, and &mut T bindings. Depth cap guards cyclic placeholders. */
static int ty_is_move(Borrow *b, Type *t, int depth);
static int ty_has_move_component(Borrow *b, Type *t, int depth);

/* Arrays cannot be moved as standalone C values, but an array nested in an
 * aggregate still makes that aggregate linear when its elements are owned. */
static int ty_has_move_component(Borrow *b, Type *t, int depth)
{
    if (!t)
        return 0;
    if (t->kind == TY_ARRAY)
        return ty_has_move_component(b, t->base, depth + 1);
    if (t->kind == TY_UNION) {
        for (size_t i = 0; i < t->members.len; i++)
            if (ty_has_move_component(b, t->members.items[i], depth + 1))
                return 1;
        return 0;
    }
    return ty_is_move(b, t, depth);
}

/* Field-level ownership transfer is opt-in through a `resource` declaration. */
static int type_is_resource(Borrow *b, Type *t)
{
    if (!t || t->kind != TY_STRUCT || !t->name)
        return 0;
    for (size_t i = 0; i < b->prog->decls.len; i++) {
        Decl *d = b->prog->decls.items[i];
        if (d->kind == DL_TYPE && !d->u.type.alias_ty
            && d->u.type.name == t->name)
            return d->u.type.is_resource;
    }
    return 0;
}

static int struct_is_move(Borrow *b, const char *name, int depth)
{
    /* Unknown depth cannot prove a composite is copyable. */
    if (depth > 8)
        return 1;
    for (size_t i = 0; i < b->prog->decls.len; i++) {
        Decl *d = b->prog->decls.items[i];
        if (d->kind != DL_TYPE || d->u.type.alias_ty
            || d->u.type.tparams.len > 0 || d->u.type.name != name)
            continue;
        if (d->u.type.is_resource)
            return 1;
        for (size_t j = 0; j < d->u.type.fields.len; j++)
            if (ty_has_move_component(b, d->u.type.fields.items[j].ty,
                                      depth + 1))
                return 1;
        return 0;
    }
    return 0;
}

static int ty_is_move(Borrow *b, Type *t, int depth)
{
    if (!t)
        return 0;
    switch (t->kind) {
    case TY_MUTREF:
        return 1;
    case TY_STRUCT:
        if (t->name && zstr_eq(t->name, "String"))
            return 1; /* owned string: moving copies the handle, not the bytes */
        return t->name ? struct_is_move(b, t->name, depth) : 0;
    case TY_UNION:
        for (size_t i = 0; i < t->members.len; i++)
            if (ty_has_move_component(b, t->members.items[i], depth + 1))
                return 1;
        return 0;
    default:
        return 0;
    }
}

/* mem::drop accepts any value with emitted destruction, including fixed
 * arrays whose elements own resources. Keep this query in sync with the
 * code generator so the borrow checker also consumes the dropped place. */
static int type_needs_drop(Borrow *b, Type *t, int depth)
{
    if (!t)
        return 0;
    /* Unknown depth cannot prove a composite has no owned resources. */
    if (depth > 16)
        return 1;
    switch (t->kind) {
    case TY_STRUCT: {
        if (t->name && zstr_eq(t->name, "String"))
            return 1;
        if (t->name) {
            char method[512];
            int n = snprintf(method, sizeof(method), "%s__free", t->name);
            if (n > 0 && (size_t)n < sizeof(method))
                for (size_t i = 0; i < b->prog->decls.len; i++) {
                    Decl *d = b->prog->decls.items[i];
                    if (d->kind != DL_FN || !d->u.fn.name
                        || !zstr_eq(d->u.fn.name, method)
                        || d->u.fn.params.len != 1 || !d->u.fn.ret
                        || d->u.fn.ret->kind != TY_VOID)
                        continue;
                    Type *param = d->u.fn.params.items[0].ty;
                    if (param && param->kind == TY_STRUCT
                        && type_eq(param, t))
                        return 1;
                }
        }
        for (size_t i = 0; i < b->prog->decls.len; i++) {
            Decl *d = b->prog->decls.items[i];
            if (d->kind != DL_TYPE || d->u.type.alias_ty
                || d->u.type.name != t->name)
                continue;
            for (size_t j = 0; j < d->u.type.fields.len; j++)
                if (type_needs_drop(b, d->u.type.fields.items[j].ty,
                                    depth + 1))
                    return 1;
            return 0;
        }
        return 0;
    }
    case TY_UNION:
        for (size_t i = 0; i < t->members.len; i++)
            if (type_needs_drop(b, t->members.items[i], depth + 1))
                return 1;
        return 0;
    case TY_ARRAY:
        return type_needs_drop(b, t->base, depth + 1);
    default:
        return 0;
    }
}

static int is_ref_binding(Borrow *b, const char *name)
{
    BVar *v = var_find(b, name);
    return v && (v->ty->kind == TY_REF || v->ty->kind == TY_MUTREF);
}

/* Root variable of &expr / *expr / field chains; NULL means untracked
 * (through parameters, derefs of references, imported values). */
static const char *resolve_root(Borrow *b, Expr *e)
{
    while (e) {
        switch (e->kind) {
        case EX_FIELD:
            e = e->u.field.base;
            continue;
        case EX_DEREF:
            e = e->u.deref;
            continue;
        case EX_INDEX:
            e = e->u.index.base;
            continue;
        case EX_IDENT:
            if (is_ref_binding(b, e->u.ident))
                return NULL;
            return var_find(b, e->u.ident) ? e->u.ident : NULL;
        default:
            return NULL;
        }
    }
    return NULL;
}

/* Reference binding at the root of a place (fields/index/deref).  NULL
 * means the place is owned or rooted in raw pointer state. */
static const char *place_ref_root(Borrow *b, Expr *e)
{
    while (e) {
        switch (e->kind) {
        case EX_FIELD: e = e->u.field.base; continue;
        case EX_INDEX: e = e->u.index.base; continue;
        case EX_DEREF: e = e->u.deref; continue;
        case EX_IDENT:
            return is_ref_binding(b, e->u.ident) ? e->u.ident : NULL;
        default: return NULL;
        }
    }
    return NULL;
}

/* Reference binding reborrowed by &*r, &mut *r, or &mut r.field. */
static const char *reborrow_root(Borrow *b, Expr *e)
{
    while (e && (e->kind == EX_FIELD || e->kind == EX_INDEX))
        e = e->kind == EX_FIELD ? e->u.field.base : e->u.index.base;
    if (e && e->kind == EX_DEREF) {
        e = e->u.deref;
        while (e && (e->kind == EX_FIELD || e->kind == EX_INDEX))
            e = e->kind == EX_FIELD ? e->u.field.base : e->u.index.base;
    }
    if (e && e->kind == EX_IDENT && is_ref_binding(b, e->u.ident))
        return e->u.ident;
    return NULL;
}

/* Resolve checked borrows through a reference binding as loans on that
 * binding; raw-pointer roots remain outside the tracked loan model. */
static const char *borrowed_place_root(Borrow *b, Expr *e)
{
    const char *root = resolve_root(b, e);
    if (root)
        return root;
    root = reborrow_root(b, e);
    return root ? root : place_ref_root(b, e);
}

static void check_ref_place_write(Borrow *b, Expr *e, const char *ref)
{
    BVar *bv = var_find(b, ref);
    if (!bv)
        return;
    if (bv->moved)
        bfatal(E0503, e->span, "use of moved value '%s'", ref);
    if (bv->ty->kind == TY_REF)
        bfatal(E0505, e->span, "cannot write through shared reference '%s'", ref);
    Loan *lk = root_locked(b, ref);
    if (lk)
        bfatal(E0505, e->span, "cannot write through '%s': mutably borrowed by '%s'",
               ref, lk->holder);
    if (root_shared(b, ref) > 0)
        bfatal(E0505, e->span,
               "cannot write through '%s': shared borrow is active", ref);
}

static void check_ref_place_read(Borrow *b, Expr *e, const char *ref)
{
    BVar *bv = var_find(b, ref);
    if (!bv)
        return;
    if (bv->moved)
        bfatal(E0503, e->span, "use of moved value '%s'", ref);
    Loan *lk = root_locked(b, ref);
    if (lk)
        bfatal(E0507, e->span, "cannot read '%s' while mutably borrowed by '%s'",
               ref, lk->holder);
}

/* Owned values with borrowed elements (str, slices, Vec[str], fields). */
static int type_contains_view(Borrow *b, Type *t, int depth)
{
    if (!t)
        return 0;
    /* A depth limit is uncertainty, not proof that the type has no views.
     * Fail closed so deeply nested references cannot bypass loan tracking. */
    if (depth > 8)
        return 1;
    switch (t->kind) {
    case TY_STR:
    case TY_REF:
    case TY_MUTREF:
    case TY_SLICE:
        return 1;
    case TY_PTR:
    case TY_ARRAY:
        return type_contains_view(b, t->base, depth + 1);
    case TY_UNION:
        for (size_t i = 0; i < t->members.len; i++)
            if (type_contains_view(b, t->members.items[i], depth + 1))
                return 1;
        return 0;
    case TY_STRUCT: {
        if (!t->name || zstr_eq(t->name, "String"))
            return 0;
        for (size_t i = 0; i < b->prog->decls.len; i++) {
            Decl *d = b->prog->decls.items[i];
            if (d->kind != DL_TYPE || d->u.type.alias_ty
                || d->u.type.name != t->name)
                continue;
            for (size_t j = 0; j < d->u.type.fields.len; j++)
                if (type_contains_view(b, d->u.type.fields.items[j].ty,
                                       depth + 1))
                    return 1;
            return 0;
        }
        return 0;
    }
    default:
        return 0;
    }
}

/* A return type that hands out a reference (including a union variant)
 * borrows the receiver; a by-value str/slice copy only inherits the
 * receiver's existing view loans. */
static int type_contains_ref(Type *t, int depth)
{
    if (!t)
        return 0;
    /* A depth limit is uncertainty, not proof that no reference exists. */
    if (depth > 8)
        return 1;
    switch (t->kind) {
    case TY_REF:
    case TY_MUTREF:
        return 1;
    case TY_UNION:
        for (size_t i = 0; i < t->members.len; i++)
            if (type_contains_ref(t->members.items[i], depth + 1))
                return 1;
        return 0;
    case TY_ARRAY:
        return type_contains_ref(t->base, depth + 1);
    default:
        return 0;
    }
}

static int root_is_local(Borrow *b, const char *root)
{
    BVar *v = var_find(b, root);
    /* A by-value owner is local storage too. Only a borrowed parameter
     * carries a loan that its caller can keep alive. */
    return v && (!v->is_param || (v->ty && v->ty->kind != TY_MUTREF
                                  && ty_is_move(b, v->ty, 0)));
}

/* ---- last-use pre-scan (NLL release points) ---- */

static void note_use(Borrow *b, Expr *e);
static void note_use_stmt(Borrow *b, Stmt *s);

/* A deferred expression reads its arguments at this block's exit. Its
 * body is not an extra statement in the forward borrow-checking walk. */
static void note_use_block(Borrow *b, Block *block)
{
    for (size_t i = 0; i < block->stmts.len; i++)
        note_use_stmt(b, block->stmts.items[i]);
    int saved = b->scanning_defer;
    b->scanning_defer = 1;
    for (size_t i = 0; i < block->stmts.len; i++) {
        Stmt *stmt = block->stmts.items[i];
        if (stmt->kind == ST_DEFER)
            note_use_stmt(b, stmt->u.defer);
    }
    b->scanning_defer = saved;
}

static void note_use_stmt(Borrow *b, Stmt *s)
{
    if (!b->scanning_defer)
        b->pos++;
    switch (s->kind) {
    case ST_LET: note_use(b, s->u.let.init); return;
    case ST_DEFER: return; /* handled at the enclosing block exit */
    case ST_IF:
        note_use(b, s->u.iff.cond);
        note_use_block(b, s->u.iff.then_blk);
        if (s->u.iff.else_stmt) {
            if (s->u.iff.else_stmt->kind == ST_IF)
                note_use_stmt(b, s->u.iff.else_stmt);
            else
                note_use_block(b, s->u.iff.else_stmt->u.block);
        }
        return;
    case ST_WHILE:
        note_use(b, s->u.whilee.cond);
        note_use_block(b, s->u.whilee.body);
        return;
    case ST_FOR_RANGE:
        note_use(b, s->u.forr.start);
        note_use(b, s->u.forr.end);
        note_use_block(b, s->u.forr.body);
        return;
    case ST_FOR_EACH:
        note_use(b, s->u.foreach.iter);
        note_use_block(b, s->u.foreach.body);
        return;
    case ST_RETURN: note_use(b, s->u.ret); return;
    case ST_EXPR: note_use(b, s->u.expr); return;
    case ST_BLOCK:
        note_use_block(b, s->u.block);
        return;
    default: return;
    }
}

static void note_use(Borrow *b, Expr *e)
{
    if (!e)
        return;
    switch (e->kind) {
    case EX_IDENT: {
        for (size_t i = 0; i < b->uses.len; i++)
            if (b->uses.items[i].name == e->u.ident) {
                if (b->pos > b->uses.items[i].pos)
                    b->uses.items[i].pos = b->pos;
                return;
            }
        UseRec u;
        u.name = e->u.ident;
        u.pos = b->pos;
        da_push(&b->uses, u);
        return;
    }
    case EX_UNARY: note_use(b, e->u.unary.e); return;
    case EX_DEREF: note_use(b, e->u.deref); return;
    case EX_FIELD: note_use(b, e->u.field.base); return;
    case EX_BINARY:
        note_use(b, e->u.binary.lhs);
        note_use(b, e->u.binary.rhs);
        return;
    case EX_ASSIGN:
        note_use(b, e->u.assign.lhs);
        note_use(b, e->u.assign.rhs);
        return;
    case EX_CALL:
        /* method receivers are part of the callee chain, not the argument
         * list; their last use must keep returned views alive */
        note_use(b, e->u.call.callee);
        for (size_t i = 0; i < e->u.call.args.len; i++)
            note_use(b, e->u.call.args.items[i]);
        return;
    case EX_INDEX:
        note_use(b, e->u.index.base);
        note_use(b, e->u.index.index);
        return;
    case EX_SLICE:
        note_use(b, e->u.slice.base);
        note_use(b, e->u.slice.start);
        note_use(b, e->u.slice.end);
        return;
    case EX_ORELSE:
        note_use(b, e->u.orelse.lhs);
        note_use(b, e->u.orelse.val);
        if (e->u.orelse.jump && e->u.orelse.jump->kind == ST_RETURN)
            note_use(b, e->u.orelse.jump->u.ret);
        return;
    case EX_ARR_LIT:
        for (size_t i = 0; i < e->u.elems.len; i++)
            note_use(b, e->u.elems.items[i]);
        return;
    case EX_CAST: note_use(b, e->u.cast.e); return;
    case EX_STRUCT_LIT:
        for (size_t i = 0; i < e->u.stlit.fields.len; i++)
            note_use(b, e->u.stlit.fields.items[i].val);
        return;
    case EX_MATCH:
        note_use(b, e->u.match.scrutinee);
        for (size_t i = 0; i < e->u.match.arms.len; i++) {
            MatchArm *a = &e->u.match.arms.items[i];
            if (a->jump) {
                note_use_stmt(b, a->jump);
            } else {
                note_use(b, a->val);
            }
        }
        return;
    case EX_TRY: note_use(b, e->u.tryy); return;
    case EX_UNWRAP: note_use(b, e->u.unwrap); return;
    case EX_COERCE: note_use(b, e->u.coerce.e); return;
    default: return;
    }
}

static int recorded_last_use(Borrow *b, const char *name)
{
    for (size_t i = 0; i < b->uses.len; i++)
        if (b->uses.items[i].name == name)
            return b->uses.items[i].pos;
    return b->pos;
}

/* ---- expression walk ---- */

typedef struct TempLoan {
    const char *root;
    const char *place;
    int exclusive;
    Span span;
} TempLoan;

static void bx_expr(Borrow *b, Expr *e);
static void walk_match(Borrow *b, Expr *m);
static void check_root_read(Borrow *b, Expr *e, const char *root);

/* Walk a borrow's operand: the root is lent, not read; nested index
 * expressions still move/consume their own operands. */
static void bx_borrow_operand(Borrow *b, Expr *e)
{
    while (e) {
        if (e->kind == EX_FIELD) {
            e = e->u.field.base;
            continue;
        }
        if (e->kind == EX_DEREF) {
            e = e->u.deref;
            continue;
        }
        break;
    }
    if (e && e->kind == EX_IDENT) {
        BVar *bv = var_find(b, e->u.ident);
        if (bv && bv->ty->kind != TY_REF && bv->ty->kind != TY_MUTREF
            && ty_is_move(b, bv->ty, 0)) {
            if (bv->moved)
                bfatal(E0503, e->span, "cannot borrow '%s': value was moved",
                       bv->name);
            return; /* lending is not a move */
        }
        check_root_read(b, e, e->u.ident);
        return;
    }
    /* non-ident bases (calls, literals, indexing) evaluate normally */
    bx_expr(b, e);
}

/* A view holder may point into another tracked owner. Validate a new
 * borrow against loans on those backing owners as well as the holder itself. */
static void check_holder_backing_borrow(Borrow *b, Expr *e,
                                        const char *holder, int borrow_mut)
{
    BVar *view = var_find(b, holder);
    /* Backing-owner conflicts apply when the borrowed place itself is a
     * reference or slice. An aggregate may contain view fields while its
     * own fields are being updated; that does not mutate the view targets. */
    if (!view || !view->ty
        || (view->ty->kind != TY_REF && view->ty->kind != TY_MUTREF
            && view->ty->kind != TY_SLICE))
        return;
    for (size_t i = 0; i < b->loans.len; i++) {
        Loan *source = &b->loans.items[i];
        if (!source->active || source->holder != holder)
            continue;
        for (size_t j = 0; j < b->loans.len; j++) {
            Loan *other = &b->loans.items[j];
            if (!other->active || other->holder == holder
                || other->root != source->root
                || !place_overlaps(other->place, source->place))
                continue;
            if (borrow_mut || other->exclusive) {
                if (other->exclusive)
                    bfatal(E0506, e->span,
                           "'%s' is already mutably borrowed by '%s'",
                           source->root, other->holder);
                bfatal(E0506, e->span,
                       "cannot mutably borrow '%s': shared borrow is active",
                       source->root);
            }
        }
    }
}

static void check_borrow(Borrow *b, Expr *e, int borrow_mut)
{
    Expr *place_expr = e->u.unary.e;
    while (place_expr->kind == EX_FIELD
           || (place_expr->kind == EX_INDEX && place_expr->u.index.base->type
               && place_expr->u.index.base->type->kind == TY_ARRAY))
        place_expr = place_expr->kind == EX_FIELD ? place_expr->u.field.base
                                                  : place_expr->u.index.base;
    /* A call result has no addressable storage for an implicit receiver
     * borrow. This also applies to copyable structs with inline arrays. */
    if (place_expr->kind == EX_CALL && place_expr->type
        && place_expr->type->kind == TY_STRUCT)
        bfatal(E0512, e->span,
               "cannot borrow a temporary struct; bind the result to a local first");
    /* reborrowing through a reference binding roots the loan at the
     * reference itself; the original loan on the pointee stays intact */
    const char *ref = reborrow_root(b, e->u.unary.e);
    if (ref) {
        BVar *rv = var_find(b, ref);
        if (!rv)
            return;
        if (rv->moved)
            bfatal(E0503, e->span, "use of moved value '%s'", ref);
        if (borrow_mut && rv->ty->kind != TY_MUTREF)
            bfatal(E0505, e->span,
                   "cannot mutably borrow through shared reference '%s'",
                   ref);
        Loan *lk = root_locked(b, ref);
        if (lk)
            bfatal(E0506, e->span, "'%s' is already mutably borrowed by '%s'",
                   ref, lk->holder);
        if (borrow_mut && root_shared(b, ref) > 0)
            bfatal(E0506, e->span,
                   "cannot mutably borrow '%s': shared borrow is active",
                   ref);
        return;
    }
    const char *root = resolve_root(b, e->u.unary.e);
    if (!root)
        return;
    const char *place = place_field_name(e->u.unary.e);
    BVar *bv = var_find(b, root);
    if (!bv)
        return;
    check_holder_backing_borrow(b, e, root, borrow_mut);
    /* Conservatively exclude even checked borrows, since derived
     * references can become raw addresses. Keep this on the declaration
     * so restoring a branch snapshot cannot erase the fact. */
    if (bv->declaration)
        bv->declaration->cleanup_address_taken = 1;
    if (bv->moved)
        bfatal(E0503, e->span, "cannot borrow '%s': value was moved", root);
    if (bv->freed)
        bfatal(E0504, e->span, "cannot borrow '%s': value was freed", root);
    if (bv->field_tracking_overflow)
        bfatal(E0510, e->span,
               "cannot borrow '%s': too many partially moved or freed "
               "fields to track safely", root);
    if (!place && bv->maybe_fields)
        bfatal(E0517, e->span,
               "cannot borrow '%s': fields may be moved or freed on "
               "another path", root);
    if (!place && (bv->nmoved_fields > 0 || bv->nfreed_fields > 0))
        bfatal(E0510, e->span,
               "cannot borrow '%s': a field was already moved or freed",
               root);
    if (place && field_moved(bv, place))
        bfatal(E0503, e->span, "cannot borrow moved field '%s.%s'",
               root, place);
    if (place && field_freed(bv, place))
        bfatal(E0504, e->span, "cannot borrow freed field '%s.%s'",
               root, place);
    Loan *lk = place_locked(b, root, place);
    if (borrow_mut) {
        if (!bv->mut)
            bfatal(E0516, e->span,
                   "'&mut %s' requires a mutable binding (let mut %s)",
                   root, root);
        if (lk)
            bfatal(E0506, e->span, "'%s' is already mutably borrowed by '%s'",
                   root, lk->holder);
        if (place_shared(b, root, place) > 0)
            bfatal(E0506, e->span,
                   "cannot mutably borrow '%s': shared borrow is active",
                   root);
    } else {
        if (lk)
            bfatal(E0506, e->span,
                   "cannot borrow '%s': active mutable borrow in '%s'",
                   root, lk->holder);
    }
}

static void check_root_write(Borrow *b, Expr *e, const char *root)
{
    BVar *bv = var_find(b, root);
    if (!bv)
        return;
    if (bv->moved)
        bfatal(E0503, e->span, "use of moved value '%s'", root);
    if (bv->freed)
        bfatal(E0504, e->span, "use of freed value '%s'", root);
    if (bv->field_tracking_overflow)
        bfatal(E0510, e->span,
               "cannot access '%s': too many partially moved or freed "
               "fields to track safely", root);
    if (bv->maybe_moved || bv->maybe_freed)
        bfatal(E0517, e->span,
               "cannot use '%s': it may be moved or freed on another path",
               root);
    if (!bv->mut)
        bfatal(E0516, e->span, "cannot mutate immutable binding '%s'", root);
    if (bv->ty && bv->ty->kind == TY_SLICE) {
        for (size_t i = 0; i < b->loans.len; i++) {
            Loan *view = &b->loans.items[i];
            if (!view->active || view->holder != root || view->exclusive)
                continue;
            for (size_t j = 0; j < b->loans.len; j++) {
                Loan *other = &b->loans.items[j];
                if (other->active && other->holder != root
                    && other->root == view->root
                    && place_overlaps(other->place, view->place))
                    bfatal(E0508, e->span,
                           "cannot mutate '%s': underlying data is borrowed "
                           "by '%s'", root, other->holder);
            }
        }
    }
    const char *place = place_field_name(e);
    Loan *lk = place_locked(b, root, place);
    if (lk)
        bfatal(E0508, e->span, "cannot mutate '%s': mutably borrowed by '%s'",
               root, lk->holder);
    if (place_shared(b, root, place) > 0)
        bfatal(E0508, e->span, "cannot mutate '%s': shared borrow is active",
               root);
}

static void check_root_read(Borrow *b, Expr *e, const char *root)
{
    BVar *bv = var_find(b, root);
    if (!bv)
        return;
    if (bv->moved)
        bfatal(E0503, e->span, "use of moved value '%s'", root);
    if (bv->freed)
        bfatal(E0504, e->span, "use of freed value '%s'", root);
    if (bv->field_tracking_overflow)
        bfatal(E0510, e->span,
               "cannot access '%s': too many partially moved or freed "
               "fields to track safely", root);
    if (bv->maybe_moved || bv->maybe_freed)
        bfatal(E0517, e->span,
               "cannot use '%s': it may be moved or freed on another path",
               root);
    Loan *lk = place_locked(b, root, place_field_name(e));
    if (lk)
        bfatal(E0507, e->span, "cannot read '%s' while mutably borrowed by '%s'",
               root, lk->holder);
}

static Expr *peel_try_unwrap(Expr *e);
static void bind_view_loans(Borrow *b, const char *holder, Expr *rhs, int replace);

/* Start with allocations whose result is known to own its storage. A
 * move-shaped read from unchecked storage can still be a shallow alias.
 * Leave calls, aggregate construction, and transfers unclassified until
 * the checker can account for their provenance. */
static int cleanup_proven_initializer(const Expr *expr)
{
    return expr && expr->kind == EX_CALL &&
           (expr->builtin_str_ctor == 1 || expr->builtin_str_ctor == 2);
}

static void collect_cleanup_owners(Borrow *b, size_t base,
                                   const Stmt ***owners, size_t *count)
{
    (*owners) = NULL;
    (*count) = 0;
    {
        for (size_t i = b->vars.len; i > base; --i) {
            const BVar *v = &b->vars.items[i - 1];
            if (!v->cleanup_proven_origin || !v->declaration ||
                v->declaration->cleanup_address_taken || !v->ty || !ty_is_move(b, v->ty, 0) ||
                v->ty->kind == TY_MUTREF || v->ty->kind == TY_REF ||
                ((v->moved || v->freed) && !v->maybe_moved && !v->maybe_freed) ||
                v->maybe_fields || v->nmoved_fields || v->nfreed_fields ||
                v->defer_cleanup_unknown || v->defer_free)
                continue;
            if (!(*owners))
                (*owners) =
                    zalloc((i - base) * sizeof(*(*owners)));
            v->declaration->cleanup_candidate = 1;
            if (v->maybe_moved || v->maybe_freed)
                v->declaration->cleanup_conditional = 1;
            (*owners)[(*count)++] = v->declaration;
        }
    }
}

static void record_fallback_return(Borrow *b, Expr *e);
static void bx_optional_expr(Borrow *b, Expr *e);

static void bx_assign(Borrow *b, Expr *e)
{
    bx_expr(b, e->u.assign.rhs);
    Expr *lhs = e->u.assign.lhs;
    const char *cleanup_root = resolve_root(b, lhs);
    BVar *cleanup_var = cleanup_root ? var_find(b, cleanup_root) : NULL;
    if (cleanup_var)
        cleanup_var->cleanup_proven_origin = 0;
    if (lhs->kind == EX_IDENT) {
        BVar *bv = var_find(b, lhs->u.ident);
        if (!bv)
            return;
        if (root_locked(b, lhs->u.ident))
            bfatal(E0508, lhs->span,
                   "cannot assign to '%s': mutably borrowed by '%s'",
                   lhs->u.ident, root_locked(b, lhs->u.ident)->holder);
        if (root_shared(b, lhs->u.ident) > 0)
            bfatal(E0508, lhs->span,
                   "cannot assign to '%s': shared borrow is active",
                   lhs->u.ident);
        if (bv->maybe_moved || bv->maybe_freed || bv->maybe_fields)
            bfatal(E0517, lhs->span,
                   "cannot overwrite '%s': it may have been moved or "
                   "freed on a conditional path", lhs->u.ident);
        if (bv->nmoved_fields > 0 || bv->nfreed_fields > 0)
            bfatal(E0510, lhs->span,
                   "cannot overwrite '%s': a field was already moved "
                   "or freed", lhs->u.ident);
        /* A live owned value is destroyed before the new value lands.
         * A moved/freed place is uninitialized, so there is nothing to
         * destroy and the assignment reinitializes it. */
        if (!bv->moved && !bv->freed && ty_is_move(b, bv->ty, 0))
            e->assign_destroy = 1;
        if (bv->declaration && !bv->declaration->cleanup_address_taken &&
            !e->comp_op && cleanup_proven_initializer(e->u.assign.rhs)) {
            bv->cleanup_proven_origin = 1;
            e->cleanup_reinitialized = bv->declaration;
        }
        bv->moved = 0; /* fresh value: MOVED -> OWNED reinitialization */
        bv->freed = 0;
        bv->maybe_moved = 0;
        bv->maybe_freed = 0;
        bv->maybe_fields = 0;
        clear_freed_fields(bv);
        clear_moved_fields(bv);
        if (type_contains_view(b, bv->ty, 0))
            bind_view_loans(b, lhs->u.ident, e->u.assign.rhs, 1);
        return;
    }
    if (lhs->kind == EX_DEREF) {
        const char *ref = place_ref_root(b, lhs);
        if (ref) {
            check_ref_place_write(b, lhs, ref);
            if (ty_is_move(b, lhs->type, 0))
                e->assign_destroy = 1;
            return;
        }
        const char *root = resolve_root(b, lhs);
        if (root)
            check_root_write(b, lhs, root);
        return;
    }
    if (lhs->kind == EX_FIELD || lhs->kind == EX_INDEX) {
        const char *ref = place_ref_root(b, lhs);
        if (ref) {
            check_ref_place_write(b, lhs, ref);
            if (lhs->kind == EX_FIELD && ty_is_move(b, lhs->type, 0))
                e->assign_destroy = 1;
            return;
        }
        const char *root = resolve_root(b, lhs);
        if (root) {
            BVar *bv = var_find(b, root);
            if (bv) {
                const char *field = place_field_name(lhs);
                if (bv->maybe_moved || bv->maybe_freed || bv->maybe_fields)
                    bfatal(E0517, lhs->span,
                           "cannot overwrite '%s': it may have been moved "
                           "or freed on a conditional path", root);
                /* Fixed-array elements are initialized storage: release
                 * the old element before storing the replacement.  Raw
                 * pointers and slices are aliases of storage owned
                 * elsewhere, so they keep plain assignment. */
                int array_elem = lhs->kind == EX_INDEX
                                 && lhs->u.index.base->type
                                 && lhs->u.index.base->type->kind == TY_ARRAY;
                if ((lhs->kind == EX_FIELD || array_elem)
                    && !field_moved(bv, field)
                    && !field_freed(bv, field)
                    && ty_is_move(b, lhs->type, 0))
                    e->assign_destroy = 1;
                unmark_field_freed(bv, field);
                unmark_field_moved(bv, field);
            }
            /* writing through a raw pointer mutates the pointee, not
             * the binding: no mutability requirement on the pointer */
            if (bv && bv->ty->kind == TY_PTR) {
                if (bv->moved)
                    bfatal(E0503, lhs->span, "use of moved value '%s'", root);
                return;
            }
            check_root_write(b, lhs, root);
            /* Other fields may still carry loans. Preserve them until
             * the aggregate is replaced or reaches its last use. */
            if (bv && (bv->ty->kind == TY_STRUCT || bv->ty->kind == TY_ARRAY)
                && type_contains_view(b, lhs->type, 0))
                bind_view_loans(b, root, e->u.assign.rhs, 0);
        }
        return;
    }
}

/* String.free() mutates the backing allocation, so it must reject both
 * moved receivers and any live borrow (a str view from .view()). */
static void check_free_receiver(Borrow *b, Expr *recv)
{
    if (place_ref_root(b, recv))
        bfatal(E0605, recv->span,
               "cannot free through a reference; free the owning "
               "binding instead");
    const char *root = resolve_root(b, recv);
    if (!root) {
        bx_expr(b, recv);
        return;
    }
    BVar *bv = var_find(b, root);
    if (!bv)
        return;
    if (bv->moved)
        bfatal(E0503, recv->span, "use of moved value '%s'", root);
    if (bv->freed)
        bfatal(E0509, recv->span, "value was already freed: '%s'", root);
    if (bv->field_tracking_overflow)
        bfatal(E0510, recv->span,
               "cannot free '%s': too many partially moved or freed "
               "fields to track safely", root);
    if (bv->maybe_moved || bv->maybe_freed)
        bfatal(E0517, recv->span,
               "cannot free '%s': it may be moved or freed on another path",
               root);
    if (bv->defer_free)
        bfatal(E0515, recv->span,
               "cannot free '%s': a deferred cleanup already frees it",
               root);
    const char *field = place_field_name(recv);
    if (field && field_freed(bv, field))
        bfatal(E0509, recv->span, "value was already freed: '%s.%s'", root,
               field);

    Loan *l = root_loan(b, root);
    if (l)
        bfatal(E0502, recv->span,
               "cannot free '%s': it is still borrowed by '%s'", root,
               l->holder);
    /* track the direct owner and released fields separately, so freeing
     * h.name does not poison h.id but does catch a second h.name.free() */
    if (recv->kind == EX_IDENT) {
        if (bv->nmoved_fields > 0 || bv->nfreed_fields > 0)
            bfatal(E0510, recv->span,
                   "cannot free '%s': a field was already moved or freed",
                   root);
        recv->cleanup_consumed = bv->declaration;
        bv->freed = 1;
        clear_freed_fields(bv);
        clear_moved_fields(bv);
    } else if (field) {
        if (field_moved(bv, field))
            bfatal(E0503, recv->span, "use of moved value '%s.%s'", root,
                   field);
        mark_field_freed(bv, field);
        unmark_field_moved(bv, field);
    }
}

static Decl *find_fn_decl(Borrow *b, const char *name);

typedef struct CallRoot {
    const char *root;
    const char *place;
    int exclusive;
} CallRoot;

typedef DA(CallRoot) CallRootList;

static void collect_view_roots(Borrow *b, Expr *e, CallRootList *roots);

static void bx_call(Borrow *b, Expr *e)
{
    Expr *callee = e->u.call.callee;
    /* mem::drop releases the resources a place owns: treat it like a
     * free for linear values, and leave trivial values untouched. */
    if (e->builtin_drop) {
        Expr *arg = e->u.call.args.len ? e->u.call.args.items[0] : NULL;
        if (!arg)
            return;
        Type *at = arg->type;
        if (at && (ty_is_move(b, at, 0) || type_needs_drop(b, at, 0))
            && (arg->kind == EX_IDENT || arg->kind == EX_FIELD)) {
            check_free_receiver(b, arg);
            return;
        }
        bx_expr(b, arg);
        return;
    }
    /* builtin String methods read the receiver: using a moved String
     * through .view()/.free() must still be rejected, but the receiver
     * itself is not consumed by the call. */
    if (e->str_recv) {
        if (e->builtin_str_method == 1)
            check_free_receiver(b, e->str_recv);
        else {
            int prev = b->read_only;
            b->read_only = 1;
            bx_expr(b, e->str_recv);
            b->read_only = prev;
        }
    }
    /* print/println args are printable (hence Copy) per sema, so they
    * can never move; inline consuming calls inside args still move */
    Decl *callee_decl = callee->kind == EX_IDENT
                            ? find_fn_decl(b, callee->u.ident) : NULL;
    DA(TempLoan) temps = {0};
    for (size_t i = 0; i < e->u.call.args.len; i++) {
        Expr *arg = e->u.call.args.items[i];
        /* A consuming method takes ownership. Auto-dereferencing its
         * receiver must not turn a loan into a second owner. */
        if (e->method_call && i == 0 && arg->type
            && arg->type->kind == TY_STRUCT && ty_is_move(b, arg->type, 0)
            && place_ref_root(b, arg))
            bfatal(E0605, arg->span, "cannot consume an owner through a reference");
        /* passing an existing &mut binding to a &mut parameter is a
         * reborrow, not a move of the reference */
        if (arg->kind == EX_IDENT && callee_decl
            && i < callee_decl->u.fn.params.len) {
            BVar *av = var_find(b, arg->u.ident);
            Type *formal = callee_decl->u.fn.params.items[i].ty;
            if (av && av->ty->kind == TY_MUTREF && formal
                && formal->kind == TY_MUTREF
                && type_eq(av->ty, formal)) {
                if (av->moved)
                    bfatal(E0503, arg->span, "use of moved value '%s'", av->name);
                Loan *lk = root_locked(b, av->name);
                if (lk)
                    bfatal(E0506, arg->span,
                           "'%s' is already mutably borrowed by '%s'",
                           av->name, lk->holder);
                TempLoan tl;
                tl.root = av->name;
                tl.place = NULL;
                tl.exclusive = 1;
                tl.span = arg->span;
                da_push(&temps, tl);
                continue;
            }
        }
        if (arg->kind == EX_UNARY && arg->u.unary.op == TK_AMP) {
            /* call-site temporary loans live exactly for this call */
            check_borrow(b, arg, arg->borrow_mut);
            TempLoan tl;
            tl.root = borrowed_place_root(b, arg->u.unary.e);
            tl.place = (reborrow_root(b, arg->u.unary.e)
                        || place_ref_root(b, arg->u.unary.e))
                           ? NULL : place_field_name(arg->u.unary.e);
            tl.exclusive = arg->borrow_mut;
            tl.span = arg->span;
            if (tl.root)
                da_push(&temps, tl);
            bx_borrow_operand(b, arg->u.unary.e);
            continue;
        }
        /* A temporary slice must stay valid through the whole call,
         * including subsequent mutable or consuming arguments. */
        if (arg->type && arg->type->kind == TY_SLICE) {
            CallRootList roots = {0};
            collect_view_roots(b, arg, &roots);
            for (size_t j = 0; j < roots.len; j++) {
                CallRoot *root = &roots.items[j];
                TempLoan tl = {root->root, root->place, 0, arg->span};
                da_push(&temps, tl);
            }
            free(roots.items);
        } else if (arg->kind == EX_IDENT && arg->type
                   && arg->type->kind == TY_STRUCT && ty_is_move(b, arg->type, 0)
                   && !e->builtin_print && !e->hash_ty) {
            TempLoan tl = {arg->u.ident, NULL, 1, arg->span};
            da_push(&temps, tl);
        }
        int prev = b->read_only;
        if (e->builtin_print)
            b->read_only = 1;
        /* hashval hashes an owned String key by reading its bytes; the
         * Map helpers store the key afterwards, so this is a borrow */
        if (e->hash_ty && e->hash_ty->kind == TY_STRUCT
            && e->hash_ty->name && zstr_eq(e->hash_ty->name, "String"))
            b->read_only = 1;
        bx_expr(b, arg);
        b->read_only = prev;
    }
    for (size_t i = 0; i < temps.len; i++)
        for (size_t j = i + 1; j < temps.len; j++)
            if (temps.items[i].root == temps.items[j].root
                && place_overlaps(temps.items[i].place,
                                  temps.items[j].place)
                && (temps.items[i].exclusive || temps.items[j].exclusive))
                bfatal(E0514, temps.items[j].span,
                       "conflicting borrows of '%s' in call arguments",
                       temps.items[i].root);
    free(temps.items);
}

/* ---- return provenance: views returned by calls borrow their args ---- */

/* expr? / expr! wrappers keep the underlying call for provenance */
static Expr *peel_try_unwrap(Expr *e)
{
    while (e && (e->kind == EX_TRY || e->kind == EX_UNWRAP))
        e = e->kind == EX_TRY ? e->u.tryy : e->u.unwrap;
    return e;
}

static void push_place_root(CallRootList *roots, const char *root,
                            const char *place, int exclusive)
{
    if (!root)
        return;
    for (size_t i = 0; i < roots->len; i++) {
        CallRoot *existing = &roots->items[i];
        if (existing->root != root)
            continue;
        if (!place || !existing->place) {
            int merged_exclusive = existing->exclusive || exclusive;
            if (!place && existing->place) {
                /* A whole-root loan subsumes every field loan for this
                 * root. */
                for (size_t j = 0; j < roots->len;) {
                    CallRoot *same_root = &roots->items[j];
                    if (same_root->root != root) {
                        j++;
                        continue;
                    }
                    merged_exclusive |= same_root->exclusive;
                    roots->items[j] = roots->items[roots->len - 1];
                    roots->len--;
                }
                CallRoot whole = {root, NULL, merged_exclusive};
                da_push(roots, whole);
                return;
            }
            existing->exclusive = merged_exclusive;
            return;
        }
        if (existing->place == place) {
            existing->exclusive |= exclusive;
            return;
        }
    }
    CallRoot cr = {root, place, exclusive};
    da_push(roots, cr);
}

static void push_call_root(CallRootList *roots, const char *root,
                           int exclusive)
{
    push_place_root(roots, root, NULL, exclusive);
}

/* Preserve every possible source root carried by a view/reference holder.
 * Branches and aggregate values can legitimately have multiple loans. */
static void push_holder_roots(Borrow *b, const char *holder,
                              CallRootList *roots, int through_binding)
{
    for (size_t i = 0; i < b->loans.len; i++) {
        Loan *l = &b->loans.items[i];
        if (!l->active || l->holder != holder)
            continue;
        if (through_binding)
            push_call_root(roots, holder, l->exclusive);
        else
            push_place_root(roots, l->root, l->place, l->exclusive);
    }
}

/* Find the callee declaration for call-site formal parameter types. */
static Decl *find_fn_decl(Borrow *b, const char *name)
{
    for (size_t i = 0; i < b->prog->decls.len; i++) {
        Decl *d = b->prog->decls.items[i];
        if (d->kind != DL_FN)
            continue;
        if (d->u.fn.name == name || (d->regname && d->regname == name))
            return d;
        if (d->u.fn.srcname && d->u.fn.srcname == name)
            return d;
    }
    return NULL;
}

static int place_through_raw_pointer(Expr *e);

static int expr_mentions_ident(Expr *e, const char *name)
{
    if (!e)
        return 0;
    switch (e->kind) {
    case EX_IDENT:
        return e->u.ident == name;
    case EX_UNARY:
        return expr_mentions_ident(e->u.unary.e, name);
    case EX_DEREF:
        return expr_mentions_ident(e->u.deref, name);
    case EX_FIELD:
        return expr_mentions_ident(e->u.field.base, name);
    case EX_INDEX:
        return expr_mentions_ident(e->u.index.base, name)
               || expr_mentions_ident(e->u.index.index, name);
    case EX_SLICE:
        return expr_mentions_ident(e->u.slice.base, name)
               || expr_mentions_ident(e->u.slice.start, name)
               || expr_mentions_ident(e->u.slice.end, name);
    case EX_CALL:
        if (expr_mentions_ident(e->u.call.callee, name)
            || expr_mentions_ident(e->str_recv, name))
            return 1;
        for (size_t i = 0; i < e->u.call.args.len; i++)
            if (expr_mentions_ident(e->u.call.args.items[i], name))
                return 1;
        return 0;
    case EX_BINARY:
        return expr_mentions_ident(e->u.binary.lhs, name)
               || expr_mentions_ident(e->u.binary.rhs, name);
    case EX_ASSIGN:
        return expr_mentions_ident(e->u.assign.lhs, name)
               || expr_mentions_ident(e->u.assign.rhs, name);
    case EX_CAST:
        return expr_mentions_ident(e->u.cast.e, name);
    case EX_COERCE:
        return expr_mentions_ident(e->u.coerce.e, name);
    case EX_STRUCT_LIT:
        for (size_t i = 0; i < e->u.stlit.fields.len; i++)
            if (expr_mentions_ident(e->u.stlit.fields.items[i].val, name))
                return 1;
        return 0;
    case EX_ARR_LIT:
        for (size_t i = 0; i < e->u.elems.len; i++)
            if (expr_mentions_ident(e->u.elems.items[i], name))
                return 1;
        return 0;
    case EX_MATCH:
        if (expr_mentions_ident(e->u.match.scrutinee, name))
            return 1;
        for (size_t i = 0; i < e->u.match.arms.len; i++)
            if (!e->u.match.arms.items[i].jump
                && expr_mentions_ident(e->u.match.arms.items[i].val, name))
                return 1;
        return 0;
    case EX_ORELSE:
        return expr_mentions_ident(e->u.orelse.lhs, name)
               || expr_mentions_ident(e->u.orelse.val, name);
    case EX_TRY:
        return expr_mentions_ident(e->u.tryy, name);
    case EX_UNWRAP:
        return expr_mentions_ident(e->u.unwrap, name);
    default:
        return 0;
    }
}

static int expr_mentions_view_origin(Expr *e, const char *param,
                                     StrList *derived)
{
    if (expr_mentions_ident(e, param))
        return 1;
    for (size_t i = 0; i < derived->len; i++)
        if (expr_mentions_ident(e, derived->items[i]))
            return 1;
    return 0;
}

static void add_view_origin(StrList *derived, const char *name)
{
    if (!name)
        return;
    for (size_t i = 0; i < derived->len; i++)
        if (derived->items[i] == name)
            return;
    da_push(derived, name);
}

static void expr_collect_view_assignments(Borrow *b, Expr *e,
                                          const char *param,
                                          StrList *derived)
{
    if (!e)
        return;
    switch (e->kind) {
    case EX_ASSIGN:
        if (e->u.assign.lhs && e->u.assign.lhs->kind == EX_IDENT
            && e->u.assign.rhs
            && type_contains_view(b, e->u.assign.rhs->type, 0)
            && !place_through_raw_pointer(e->u.assign.rhs)
            && expr_mentions_view_origin(e->u.assign.rhs, param, derived))
            add_view_origin(derived, e->u.assign.lhs->u.ident);
        expr_collect_view_assignments(b, e->u.assign.lhs, param, derived);
        expr_collect_view_assignments(b, e->u.assign.rhs, param, derived);
        break;
    case EX_UNARY:
        expr_collect_view_assignments(b, e->u.unary.e, param, derived);
        break;
    case EX_DEREF:
        expr_collect_view_assignments(b, e->u.deref, param, derived);
        break;
    case EX_FIELD:
        expr_collect_view_assignments(b, e->u.field.base, param, derived);
        break;
    case EX_INDEX:
        expr_collect_view_assignments(b, e->u.index.base, param, derived);
        expr_collect_view_assignments(b, e->u.index.index, param, derived);
        break;
    case EX_SLICE:
        expr_collect_view_assignments(b, e->u.slice.base, param, derived);
        expr_collect_view_assignments(b, e->u.slice.start, param, derived);
        expr_collect_view_assignments(b, e->u.slice.end, param, derived);
        break;
    case EX_CALL:
        expr_collect_view_assignments(b, e->u.call.callee, param, derived);
        expr_collect_view_assignments(b, e->str_recv, param, derived);
        for (size_t i = 0; i < e->u.call.args.len; i++)
            expr_collect_view_assignments(b, e->u.call.args.items[i], param,
                                          derived);
        break;
    case EX_BINARY:
        expr_collect_view_assignments(b, e->u.binary.lhs, param, derived);
        expr_collect_view_assignments(b, e->u.binary.rhs, param, derived);
        break;
    case EX_CAST:
        expr_collect_view_assignments(b, e->u.cast.e, param, derived);
        break;
    case EX_COERCE:
        expr_collect_view_assignments(b, e->u.coerce.e, param, derived);
        break;
    case EX_STRUCT_LIT:
        for (size_t i = 0; i < e->u.stlit.fields.len; i++)
            expr_collect_view_assignments(b, e->u.stlit.fields.items[i].val,
                                          param, derived);
        break;
    case EX_ARR_LIT:
        for (size_t i = 0; i < e->u.elems.len; i++)
            expr_collect_view_assignments(b, e->u.elems.items[i], param,
                                          derived);
        break;
    case EX_MATCH:
        expr_collect_view_assignments(b, e->u.match.scrutinee, param,
                                      derived);
        for (size_t i = 0; i < e->u.match.arms.len; i++)
            expr_collect_view_assignments(b, e->u.match.arms.items[i].val,
                                          param, derived);
        break;
    case EX_ORELSE:
        expr_collect_view_assignments(b, e->u.orelse.lhs, param, derived);
        expr_collect_view_assignments(b, e->u.orelse.val, param, derived);
        break;
    case EX_TRY:
        expr_collect_view_assignments(b, e->u.tryy, param, derived);
        break;
    case EX_UNWRAP:
        expr_collect_view_assignments(b, e->u.unwrap, param, derived);
        break;
    default:
        break;
    }
}

static void block_collect_view_origins(Borrow *b, Block *block,
                                       const char *param, StrList *derived);

static void stmt_collect_view_origins(Borrow *b, Stmt *s,
                                      const char *param, StrList *derived)
{
    if (!s)
        return;
    switch (s->kind) {
    case ST_LET:
        if (s->u.let.init
            && type_contains_view(b, s->u.let.init->type, 0)
            && !place_through_raw_pointer(s->u.let.init)
            && expr_mentions_view_origin(s->u.let.init, param, derived)) {
            add_view_origin(derived, s->u.let.name);
        }
        expr_collect_view_assignments(b, s->u.let.init, param, derived);
        break;
    case ST_EXPR:
        expr_collect_view_assignments(b, s->u.expr, param, derived);
        break;
    case ST_IF:
        block_collect_view_origins(b, s->u.iff.then_blk, param, derived);
        stmt_collect_view_origins(b, s->u.iff.else_stmt, param, derived);
        break;
    case ST_WHILE:
        block_collect_view_origins(b, s->u.whilee.body, param, derived);
        break;
    case ST_FOR_RANGE:
        block_collect_view_origins(b, s->u.forr.body, param, derived);
        break;
    case ST_FOR_EACH:
        block_collect_view_origins(b, s->u.foreach.body, param, derived);
        break;
    case ST_BLOCK:
        block_collect_view_origins(b, s->u.block, param, derived);
        break;
    case ST_DEFER:
        stmt_collect_view_origins(b, s->u.defer, param, derived);
        break;
    default:
        break;
    }
}

static void block_collect_view_origins(Borrow *b, Block *block,
                                       const char *param, StrList *derived)
{
    if (!block)
        return;
    for (size_t i = 0; i < block->stmts.len; i++)
        stmt_collect_view_origins(b, block->stmts.items[i], param, derived);
}

static int block_returns_view_from_param(Borrow *b, Block *block,
                                         const char *param,
                                         StrList *derived);

static int stmt_returns_view_from_param(Borrow *b, Stmt *s,
                                        const char *param, StrList *derived)
{
    if (!s)
        return 0;
    switch (s->kind) {
    case ST_RETURN:
        return s->u.ret && type_contains_view(b, s->u.ret->type, 0)
               && expr_mentions_view_origin(s->u.ret, param, derived)
               && !place_through_raw_pointer(s->u.ret);
    case ST_IF:
        if (block_returns_view_from_param(b, s->u.iff.then_blk, param,
                                          derived))
            return 1;
        return stmt_returns_view_from_param(b, s->u.iff.else_stmt, param,
                                            derived);
    case ST_WHILE:
        return block_returns_view_from_param(b, s->u.whilee.body, param,
                                             derived);
    case ST_FOR_RANGE:
        return block_returns_view_from_param(b, s->u.forr.body, param,
                                             derived);
    case ST_FOR_EACH:
        return block_returns_view_from_param(b, s->u.foreach.body, param,
                                             derived);
    case ST_BLOCK:
        return block_returns_view_from_param(b, s->u.block, param, derived);
    case ST_DEFER:
        return stmt_returns_view_from_param(b, s->u.defer, param, derived);
    default:
        return 0;
    }
}

static int block_returns_view_from_param(Borrow *b, Block *block,
                                         const char *param, StrList *derived)
{
    if (!block)
        return 0;
    for (size_t i = 0; i < block->stmts.len; i++) {
        if (stmt_returns_view_from_param(b, block->stmts.items[i], param,
                                         derived))
            return 1;
    }
    return 0;
}

static int method_returns_view_from_receiver(Borrow *b, Expr *call)
{
    Expr *callee = call->u.call.callee;
    if (!callee || callee->kind != EX_IDENT)
        return 0;
    Decl *decl = find_fn_decl(b, callee->u.ident);
    if (!decl || decl->u.fn.params.len == 0 || !decl->u.fn.body)
        return 0;
    StrList derived = {0};
    const char *receiver = decl->u.fn.params.items[0].name;
    block_collect_view_origins(b, decl->u.fn.body, receiver, &derived);
    int found = block_returns_view_from_param(b, decl->u.fn.body, receiver,
                                              &derived);
    free(derived.items);
    return found;
}

/* Indexing a slice addresses its backing storage, even when the slice
 * itself is a temporary returned from a call. */
static Expr *indexed_slice(Expr *place)
{
    while (place && (place->kind == EX_FIELD || place->kind == EX_INDEX)) {
        if (place->kind == EX_INDEX && place->u.index.base->type
            && place->u.index.base->type->kind == TY_SLICE)
            return place->u.index.base;
        place = place->kind == EX_FIELD ? place->u.field.base
                                        : place->u.index.base;
    }
    return NULL;
}

/* Roots a callee may have captured into its returned view: borrowed
 * receiver (&v / &mut v), slice arguments, and reference/slice locals
 * chained through their own holder loans. */
static void extract_call_roots(Borrow *b, Expr *call, CallRootList *roots)
{
    if (call->str_recv)
        push_call_root(roots, resolve_root(b, call->str_recv), 0);
    int method = call->method_call;
    for (size_t i = 0; i < call->u.call.args.len; i++) {
        Expr *arg = call->u.call.args.items[i];
        if (method && i == 0 && arg->kind == EX_UNARY
            && arg->u.unary.op == TK_AMP
            && call->type && call->type->kind != TY_REF
            && call->type->kind != TY_MUTREF
            && call->type->kind != TY_SLICE
            && !type_contains_ref(call->type, 0)) {
            /* method returning an element copy (Vec[str].get): the copy
            * inherits loans held by the receiver, not a borrow of it */
            const char *recv = borrowed_place_root(b, arg->u.unary.e);
            if (recv) {
                push_holder_roots(b, recv, roots, 0);
                /* A by-value result can still contain a view into the
                 * receiver. Keep that place borrowed while the result lives;
                 * inherited holder loans alone miss methods returning views
                 * into their own receiver. */
                if (type_contains_view(b, call->type, 0)
                    && method_returns_view_from_receiver(b, call))
                    push_place_root(roots, recv,
                                    place_field_name(arg->u.unary.e), 0);
            }
            continue;
        }
        if ((arg->kind == EX_UNARY && arg->u.unary.op == TK_AMP)
            || arg->kind == EX_SLICE) {
            collect_view_roots(b, arg, roots);
            continue;
        }
        if (!method && arg->kind == EX_IDENT && arg->type
            && arg->type->kind == TY_STR) {
            /* free functions returning str may return a view of this arg;
             * method receivers are excluded because Vec.get returns a
             * value that does not borrow the vector itself. */
            push_holder_roots(b, arg->u.ident, roots, 0);
            continue;
        }
        if (!method && arg->kind == EX_CALL && arg->builtin_str_method == 2) {
            /* trim(s.view()) borrows the String behind the temporary view */
            push_call_root(roots, resolve_root(b, arg->str_recv), 0);
            continue;
        }
        if (arg->kind == EX_CALL && type_contains_view(b, arg->type, 0)) {
            /* Preserve the source of a view returned through a nested call,
             * such as id(vec.getref(i)) or id(string.view()). */
            extract_call_roots(b, arg, roots);
            continue;
        }
        if (arg->kind == EX_IDENT) {
            BVar *bv = var_find(b, arg->u.ident);
            if (!bv)
                continue;
            if (bv->ty->kind == TY_REF || bv->ty->kind == TY_MUTREF) {
                /* Keep returned aliases rooted at the reference binding and
                 * at every original owner carried by that binding. */
                push_holder_roots(b, arg->u.ident, roots, 1);
                push_holder_roots(b, arg->u.ident, roots, 0);
            } else if (type_contains_view(b, bv->ty, 0)) {
                push_holder_roots(b, arg->u.ident, roots, 0);
            }
        }
    }
}

/* Raw-pointer places belong to the unsafe allocator domain, not to a
 * tracked owner binding. */
static int place_through_raw_pointer(Expr *e)
{
    while (e) {
        if (e->kind == EX_FIELD) {
            e = e->u.field.base;
            continue;
        }
        if (e->kind == EX_INDEX) {
            if (e->u.index.base->type
                && e->u.index.base->type->kind == TY_PTR)
                return 1;
            e = e->u.index.base;
            continue;
        }
        if (e->kind == EX_DEREF) {
            if (e->u.deref->type && e->u.deref->type->kind == TY_PTR)
                return 1;
            e = e->u.deref;
            continue;
        }
        return 0;
    }
    return 0;
}

/* Roots whose storage may be embedded in a view-bearing value. */
static void collect_view_roots(Borrow *b, Expr *e, CallRootList *roots)
{
    if (!e)
        return;
    switch (e->kind) {
    case EX_IDENT:
        push_holder_roots(b, e->u.ident, roots, 0);
        return;
    case EX_FIELD:
    case EX_INDEX: {
        if (place_through_raw_pointer(e))
            return;
        const char *root = resolve_root(b, e);
        if (root) {
            push_place_root(roots, root, place_field_name(e), 0);
            push_holder_roots(b, root, roots, 0);
            return;
        }
        const char *ref = place_ref_root(b, e);
        if (ref) {
            push_holder_roots(b, ref, roots, 0);
            return;
        }
        Expr *base = e->kind == EX_FIELD ? e->u.field.base
                                         : e->u.index.base;
        collect_view_roots(b, base, roots);
        return;
    }
    case EX_DEREF: {
        if (e->u.deref->type && e->u.deref->type->kind == TY_PTR)
            return;
        const char *ref = place_ref_root(b, e);
        if (ref) {
            push_holder_roots(b, ref, roots, 0);
            return;
        }
        collect_view_roots(b, e->u.deref, roots);
        return;
    }
    case EX_SLICE:
        if (e->u.slice.base->type
            && e->u.slice.base->type->kind == TY_PTR)
            return; /* raw-pointer slices have no tracked owner */
        if (e->u.slice.base->type
            && (e->u.slice.base->type->kind == TY_STR
                || e->u.slice.base->type->kind == TY_SLICE)) {
            /* A subview copies the backing pointer. Keep the original
             * owners borrowed after the intermediate view's last use. */
            collect_view_roots(b, e->u.slice.base, roots);
            return;
        }
        {
            const char *root = resolve_root(b, e->u.slice.base);
            if (root) {
                push_place_root(roots, root,
                                place_field_name(e->u.slice.base), 0);
                return;
            }
            collect_view_roots(b, e->u.slice.base, roots);
        }
        return;
    case EX_CALL:
        extract_call_roots(b, e, roots);
        return;
    case EX_UNARY:
        if (e->u.unary.op == TK_AMP) {
            Expr *slice = indexed_slice(e->u.unary.e);
            if (slice) {
                CallRootList backing = {0};
                collect_view_roots(b, slice, &backing);
                for (size_t i = 0; i < backing.len; i++) {
                    CallRoot *source = &backing.items[i];
                    push_place_root(roots, source->root, source->place,
                                    e->borrow_mut || source->exclusive);
                }
                free(backing.items);
                return;
            }
            const char *ref = reborrow_root(b, e->u.unary.e);
            if (ref) {
                push_call_root(roots, ref, e->borrow_mut);
                push_holder_roots(b, ref, roots, 0);
            } else {
                const char *root = borrowed_place_root(b, e->u.unary.e);
                push_place_root(roots, root,
                                place_field_name(e->u.unary.e), e->borrow_mut);
                /* Borrowing through a local slice/view must keep its backing
                 * owners alive along with the local holder itself. */
                push_holder_roots(b, root, roots, 0);
            }
            return;
        }
        collect_view_roots(b, e->u.unary.e, roots);
        return;
    case EX_MATCH:
        for (size_t i = 0; i < e->u.match.arms.len; i++) {
            MatchArm *a = &e->u.match.arms.items[i];
            if (!a->jump)
                collect_view_roots(b, a->val, roots);
        }
        return;
    case EX_ORELSE:
        collect_view_roots(b, e->u.orelse.lhs, roots);
        collect_view_roots(b, e->u.orelse.val, roots);
        return;
    case EX_TRY:
        collect_view_roots(b, e->u.tryy, roots);
        return;
    case EX_UNWRAP:
        collect_view_roots(b, e->u.unwrap, roots);
        return;
    case EX_COERCE:
        collect_view_roots(b, e->u.coerce.e, roots);
        return;
    case EX_CAST:
        collect_view_roots(b, e->u.cast.e, roots);
        return;
    case EX_STRUCT_LIT:
        for (size_t i = 0; i < e->u.stlit.fields.len; i++)
            collect_view_roots(b, e->u.stlit.fields.items[i].val, roots);
        return;
    case EX_ARR_LIT:
        for (size_t i = 0; i < e->u.elems.len; i++)
            collect_view_roots(b, e->u.elems.items[i], roots);
        return;
    default:
        return;
    }
}

/* Rebinding a view-bearing destination replaces its old loans with the
 * roots of the new value, including match arms and aggregate literals. */
static void bind_view_loans(Borrow *b, const char *holder, Expr *rhs, int replace)
{
    CallRootList roots = {0};
    collect_view_roots(b, rhs, &roots);
    if (replace)
        for (size_t i = 0; i < b->loans.len; i++)
            if (b->loans.items[i].holder == holder)
                b->loans.items[i].active = 0;
    Expr *src = peel_try_unwrap(rhs);
    if (src && src->kind == EX_IDENT) {
        BVar *sv = var_find(b, src->u.ident);
        if (sv && sv->ty && ty_is_move(b, sv->ty, 0))
            for (size_t i = 0; i < b->loans.len; i++)
                if (b->loans.items[i].holder == src->u.ident)
                    b->loans.items[i].active = 0;
    }
    for (size_t i = 0; i < roots.len; i++) {
        if (!roots.items[i].root)
            continue;
        Loan l;
        memset(&l, 0, sizeof(l));
        l.holder = holder;
        l.root = roots.items[i].root;
        l.place = roots.items[i].place;
        l.exclusive = roots.items[i].exclusive;
        l.active = 1;
        l.last_use = recorded_last_use(b, holder);
        l.origin = rhs->span;
        da_push(&b->loans, l);
    }
    free(roots.items);
}

static void bx_expr(Borrow *b, Expr *e)
{
    if (!e)
        return;
    switch (e->kind) {
    case EX_IDENT: {
        BVar *bv = var_find(b, e->u.ident);
        if (!bv)
            return;
        if (bv->freed)
            bfatal(E0504, e->span, "use of freed value '%s'", bv->name);
        if (bv->ty->kind == TY_REF)
            return; /* shared references are Copy */
        if (bv->ty->kind == TY_MUTREF) {
            /* &mut T is linear: using it as a value moves the invitation */
            if (bv->moved)
                bfatal(E0503, e->span, "use of moved value '%s'", bv->name);
            if (bv->defer_used)
                bfatal(E0515, e->span,
                       "cannot move '%s': a deferred cleanup still uses it",
                       bv->name);
            Loan *lk = root_locked(b, bv->name);
            if (lk)
                bfatal(E0502, e->span,
                       "cannot move '%s': mutably borrowed by '%s'",
                       bv->name, lk->holder);
            if (root_shared(b, bv->name) > 0)
                bfatal(E0506, e->span,
                       "cannot move '%s': shared borrow is active",
                       bv->name);
            bv->moved = 1;
            return;
        }
        if (b->read_only && bv->ty->kind == TY_STRUCT && bv->ty->name
            && zstr_eq(bv->ty->name, "String")) {
            check_root_read(b, e, e->u.ident);
            return;
        }
        if (ty_is_move(b, bv->ty, 0)) {
            if (bv->moved)
                bfatal(E0503, e->span, "use of moved value '%s'", bv->name);
            if (bv->nmoved_fields > 0)
                bfatal(E0510, e->span,
                       "cannot move '%s': a field was already moved",
                       bv->name);
            if (bv->nfreed_fields > 0)
                bfatal(E0510, e->span,
                       "cannot move '%s': a field was already freed",
                       bv->name);
            if (bv->defer_used)
                bfatal(E0515, e->span,
                       "cannot move '%s': a deferred cleanup still uses it",
                       bv->name);
            Loan *rl = root_loan(b, bv->name);
            if (rl && rl->origin.file) {
                char msg[256];
                snprintf(msg, sizeof(msg),
                         "cannot move '%s': it is still borrowed by '%s'",
                         bv->name, rl->holder);
                Diagnostic d;
                memset(&d, 0, sizeof(d));
                d.severity = DIAG_ERR;
                d.code = "E0502";
                d.message = msg;
                d.primary.file = e->span.file;
                d.primary.line = (int)e->span.line;
                d.primary.col = (int)e->span.col;
                d.primary.len = (int)(e->span.end > e->span.start
                                         ? e->span.end - e->span.start : 1);
                d.primary.src_ptr = e->span.start;
                d.primary.label = "move occurs here";
                d.secondary.file = rl->origin.file;
                d.secondary.line = (int)rl->origin.line;
                d.secondary.col = (int)rl->origin.col;
                d.secondary.len = (int)(rl->origin.end > rl->origin.start
                                          ? rl->origin.end - rl->origin.start
                                          : 1);
                d.secondary.src_ptr = rl->origin.start;
                d.secondary.label = "borrow of this value is still active";
                diag_emit(&d);
                exit(1);
            }
            if (rl)
                bfatal(E0502, e->span,
                       "cannot move '%s': it is still borrowed by '%s'",
                       bv->name, rl->holder);
            e->cleanup_consumed = bv->declaration;
            bv->moved = 1;
            return;
        }
        check_root_read(b, e, e->u.ident);
        return;
    }
    case EX_UNARY:
        if (e->u.unary.op == TK_AMP) {
            check_borrow(b, e, e->borrow_mut);
            bx_borrow_operand(b, e->u.unary.e);
            return;
        }
        bx_expr(b, e->u.unary.e);
        return;
    case EX_DEREF: {
        const char *ref = place_ref_root(b, e);
        if (ref) {
            check_ref_place_read(b, e, ref);
            return;
        }
        bx_expr(b, e->u.deref);
        const char *root = resolve_root(b, e);
        if (root)
            check_root_read(b, e, root);
        return;
    }
    case EX_FIELD: {
        const char *ref = place_ref_root(b, e);
        if (ref) {
            check_ref_place_read(b, e, ref);
            return;
        }
        const char *root = resolve_root(b, e);
        const char *field = place_field_name(e);
        BVar *bv = root ? var_find(b, root) : NULL;
        if (field && field_moved(bv, field))
            bfatal(E0503, e->span, "use of moved value '%s.%s'", root, field);
        if (!b->read_only && ty_is_move(b, e->type, 0)) {
            /* A direct owned field may be moved out, leaving the outer
             * binding partially moved; deeper or borrowed fields cannot. */
            if (e->u.field.base->kind != EX_IDENT || !root || !bv
                || !type_is_resource(b, bv->ty))
                bfatal(E0511, e->span,
                       "cannot move field '%s' out of a resource container; "
                       "move the whole value instead", e->u.field.name);
            check_root_read(b, e, root);
            Loan *loan = place_loan(b, root, field);
            if (loan)
                bfatal(E0502, e->span,
                       "cannot move '%s.%s': it is still borrowed by '%s'",
                       root, e->u.field.name, loan->holder);
            if (field && field_freed(bv, field))
                bfatal(E0504, e->span, "use of freed value '%s.%s'", root, field);
            mark_field_moved(bv, e->u.field.name);
            return;
        }
        if (root) {
            /* reading a field is a use of the root, never a move of it */
            check_root_read(b, e, root);
            if (field && field_freed(bv, field))
                bfatal(E0504, e->span, "use of freed value '%s.%s'", root, field);
            Expr *base = e->u.field.base;
            while (base && base->kind == EX_FIELD)
                base = base->u.field.base;
            if (base && base->kind == EX_DEREF)
                base = base->u.deref;
            if (base && base->kind != EX_IDENT)
                bx_expr(b, base);
            return;
        }
        bx_expr(b, e->u.field.base);
        return;
    }
    case EX_ASSIGN:
        bx_assign(b, e);
        return;
    case EX_CALL:
        bx_call(b, e);
        return;
    case EX_BINARY: {
        int stringish = e->type && e->type->kind == TY_STRUCT
                        && e->type->name && zstr_eq(e->type->name, "String");
        if (!stringish && (e->u.binary.op == TK_EQ
                           || e->u.binary.op == TK_NEQ
                           || e->u.binary.op == TK_LT
                           || e->u.binary.op == TK_LE
                           || e->u.binary.op == TK_GT
                           || e->u.binary.op == TK_GE)) {
            Type *lt = e->u.binary.lhs->type;
            Type *rt = e->u.binary.rhs->type;
            stringish = (lt && (lt->kind == TY_STR
                                || (lt->kind == TY_STRUCT && lt->name
                                    && zstr_eq(lt->name, "String"))))
                        || (rt && (rt->kind == TY_STR
                                   || (rt->kind == TY_STRUCT && rt->name
                                       && zstr_eq(rt->name, "String"))));
        }
        int prev = b->read_only;
        if (stringish)
            b->read_only = 1;
        bx_expr(b, e->u.binary.lhs);
        if (e->u.binary.op == TK_ANDAND || e->u.binary.op == TK_OROR)
            bx_optional_expr(b, e->u.binary.rhs);
        else
            bx_expr(b, e->u.binary.rhs);
        b->read_only = prev;
        return;
    }
    case EX_INDEX: {
        const char *ref = place_ref_root(b, e);
        if (ref) {
            check_ref_place_read(b, e, ref);
            return;
        }
        bx_expr(b, e->u.index.base);
        bx_expr(b, e->u.index.index);
        return;
    }
    case EX_ARR_LIT:
        for (size_t i = 0; i < e->u.elems.len; i++)
            bx_expr(b, e->u.elems.items[i]);
        return;
    case EX_ORELSE:
        bx_expr(b, e->u.orelse.lhs);
        bx_optional_expr(b, e->u.orelse.val);
        if (e->u.orelse.jump) {
            if (e->u.orelse.jump->kind == ST_RETURN)
                record_fallback_return(b, e);
            else
                collect_cleanup_owners(b, b->cleanup_loop_base,
                                       &e->failure_owners, &e->failure_owner_count);
        }
        return;
    case EX_SLICE: {
        /* slicing takes a shared read of the root for sub's lifetime */
        const char *root = resolve_root(b, e->u.slice.base);
        if (root)
            check_root_read(b, e, root);
        bx_expr(b, e->u.slice.base);
        bx_expr(b, e->u.slice.start);
        bx_expr(b, e->u.slice.end);
        return;
    }
    case EX_CAST:
        bx_expr(b, e->u.cast.e);
        return;
    case EX_STRUCT_LIT:
        for (size_t i = 0; i < e->u.stlit.fields.len; i++)
            bx_expr(b, e->u.stlit.fields.items[i].val);
        return;
    case EX_MATCH:
        walk_match(b, e);
        return;
    case EX_TRY:
        bx_expr(b, e->u.tryy);
        collect_cleanup_owners(b, 0, &e->failure_owners, &e->failure_owner_count);
        return;
    case EX_UNWRAP:
        bx_expr(b, e->u.unwrap);
        return;
    case EX_COERCE:
        bx_expr(b, e->u.coerce.e);
        return;
    default:
        return;
    }
}

/* Reject returning borrowed data rooted in a local binding.  Parameters
 * are allowed: the caller tracks provenance through transfer_call_loans. */
static const char *local_borrow_origin(Borrow *b, const char *root, int depth)
{
    if (!root || depth > (int)b->vars.len)
        return NULL;
    BVar *v = var_find(b, root);
    if (!v || v->is_param)
        return NULL;
    if (v->ty && (v->ty->kind == TY_REF || v->ty->kind == TY_MUTREF)) {
        for (size_t i = 0; i < b->loans.len; i++) {
            Loan *l = &b->loans.items[i];
            if (l->active && l->holder == root) {
                const char *local = local_borrow_origin(b, l->root,
                                                        depth + 1);
                if (local)
                    return local;
            }
        }
        /* No tracked loan means the reference came through an unchecked
         * boundary, so its pointee origin is unknown here. */
        return NULL;
    }
    return root;
}

/* Return the binding whose storage is directly addressed by &place.  Unlike
* resolve_root, this includes reference bindings: &r addresses the local
* parameter slot, while &*r addresses the pointee and has no direct root. */
static const char *borrowed_binding_root(Borrow *b, Expr *e)
{
    int projected = 0;
    int indirect = 0;
    while (e && (e->kind == EX_FIELD || e->kind == EX_INDEX)) {
        projected = 1;
        if (e->kind == EX_INDEX && e->u.index.base->type
            && (e->u.index.base->type->kind == TY_PTR
                || e->u.index.base->type->kind == TY_SLICE
                || e->u.index.base->type->kind == TY_STR))
            indirect = 1;
        e = e->kind == EX_FIELD ? e->u.field.base : e->u.index.base;
    }
    if (e && e->kind == EX_IDENT && var_find(b, e->u.ident)) {
        /* Field/index syntax through a reference binding addresses its
         * pointee; indexing a view or pointer also addresses backing storage.
         * A bare &r still addresses r's own storage. */
        BVar *v = var_find(b, e->u.ident);
        if (projected && (indirect || is_ref_binding(b, e->u.ident)
                          || (v->ty && v->ty->kind == TY_PTR)))
            return NULL;
        return e->u.ident;
    }
    return NULL;
}

static void check_return_escape(Borrow *b, Expr *raw)
{
    Expr *e = peel_try_unwrap(raw);
    if (!e)
        return;
    if (e->kind == EX_UNARY && e->u.unary.op == TK_AMP) {
        const char *binding = borrowed_binding_root(b, e->u.unary.e);
        BVar *v = binding ? var_find(b, binding) : NULL;
        if (v && !v->is_param)
            bfatal(E0512, e->span,
                   "cannot return reference to local variable '%s'", binding);
        if (v && v->is_param)
            bfatal(E0512, e->span,
                   "cannot return reference to parameter binding '%s'", binding);
        const char *ref = reborrow_root(b, e->u.unary.e);
        const char *local = local_borrow_origin(b, ref, 0);
        if (local)
            bfatal(E0512, e->span,
                   "cannot return reference to local variable '%s'", local);
        if (!indexed_slice(e->u.unary.e))
            return;
    }
    if (!e->type || !type_contains_view(b, e->type, 0))
        return;
    CallRootList roots = {0};
    collect_view_roots(b, e, &roots);
    for (size_t i = 0; i < roots.len; i++)
        if (roots.items[i].root && root_is_local(b, roots.items[i].root))
            bfatal(E0512, e->span, "cannot return borrowed data from local '%s'",
                   roots.items[i].root);
    free(roots.items);
}

/* ---- statements ---- */

static int b_block(Borrow *b, Block *blk);
static int b_stmt(Borrow *b, Stmt *s);

static void scan_defer_stmt(Borrow *b, Stmt *s);

static void scan_defer_expr(Borrow *b, Expr *e, int reads_only)
{
    if (!e)
        return;
    switch (e->kind) {
    case EX_IDENT: {
        BVar *bv = var_find(b, e->u.ident);
        if (bv) {
            bv->defer_used = 1;
            if (!reads_only)
                bv->defer_cleanup_unknown = 1;
        }
        return;
    }
    case EX_UNARY: scan_defer_expr(b, e->u.unary.e, 0); return;
    case EX_DEREF: scan_defer_expr(b, e->u.deref, 0); return;
    case EX_FIELD: scan_defer_expr(b, e->u.field.base, 0); return;
    case EX_BINARY: {
        TokenKind op = e->u.binary.op;
        int compare = op == TK_EQ || op == TK_NEQ || op == TK_LT ||
                      op == TK_LE || op == TK_GT || op == TK_GE;
        scan_defer_expr(b, e->u.binary.lhs, compare);
        scan_defer_expr(b, e->u.binary.rhs, compare);
        return;
    }
    case EX_ASSIGN:
        scan_defer_expr(b, e->u.assign.lhs, 0);
        scan_defer_expr(b, e->u.assign.rhs, 0);
        return;
    case EX_CALL:
        if (e->builtin_str_method == 1 && e->str_recv
            && e->str_recv->kind == EX_IDENT) {
            BVar *bv = var_find(b, e->str_recv->u.ident);
            if (bv) {
                if (bv->freed)
                    bfatal(E0509, e->span,
                           "cannot defer free of already-freed '%s'",
                           bv->name);
                bv->defer_free = 1;
            }
        }
        if (e->str_recv)
            scan_defer_expr(b, e->str_recv,
                            e->builtin_str_method == 3 ||
                            (reads_only && e->builtin_str_method == 2));
        for (size_t i = 0; i < e->u.call.args.len; i++)
            scan_defer_expr(b, e->u.call.args.items[i], 0);
        return;
    case EX_INDEX:
        scan_defer_expr(b, e->u.index.base, 0);
        scan_defer_expr(b, e->u.index.index, 0);
        return;
    case EX_CAST: scan_defer_expr(b, e->u.cast.e, 0); return;
    case EX_TRY: scan_defer_expr(b, e->u.tryy, 0); return;
    case EX_UNWRAP: scan_defer_expr(b, e->u.unwrap, 0); return;
    case EX_COERCE: scan_defer_expr(b, e->u.coerce.e, 0); return;
    case EX_GENERIC: scan_defer_expr(b, e->u.generic.base, 0); return;
    case EX_SLICE:
        scan_defer_expr(b, e->u.slice.base, 0);
        scan_defer_expr(b, e->u.slice.start, 0);
        scan_defer_expr(b, e->u.slice.end, 0);
        return;
    case EX_ORELSE:
        scan_defer_expr(b, e->u.orelse.lhs, 0);
        scan_defer_expr(b, e->u.orelse.val, 0);
        if (e->u.orelse.jump)
            scan_defer_stmt(b, e->u.orelse.jump);
        return;
    case EX_ARR_LIT:
        for (size_t i = 0; i < e->u.elems.len; i++)
            scan_defer_expr(b, e->u.elems.items[i], 0);
        return;
    case EX_STRUCT_LIT:
        for (size_t i = 0; i < e->u.stlit.fields.len; i++)
            scan_defer_expr(b, e->u.stlit.fields.items[i].val, 0);
        return;
    case EX_MATCH:
        scan_defer_expr(b, e->u.match.scrutinee, 0);
        for (size_t i = 0; i < e->u.match.arms.len; i++) {
            MatchArm *arm = &e->u.match.arms.items[i];
            scan_defer_expr(b, arm->val, 0);
            if (arm->jump)
                scan_defer_stmt(b, arm->jump);
        }
        return;
    default: return;
    }
}

static void scan_defer_idents(Borrow *b, Expr *e)
{
    scan_defer_expr(b, e, 0);
}

static void scan_defer_block(Borrow *b, Block *blk)
{
    for (size_t i = 0; i < blk->stmts.len; i++)
        scan_defer_stmt(b, blk->stmts.items[i]);
}

static void scan_defer_stmt(Borrow *b, Stmt *s)
{
    switch (s->kind) {
    case ST_EXPR: scan_defer_idents(b, s->u.expr); break;
    case ST_DEFER: scan_defer_stmt(b, s->u.defer); break;
    case ST_BLOCK: scan_defer_block(b, s->u.block); break;
    case ST_LET: scan_defer_idents(b, s->u.let.init); break;
    case ST_IF:
        scan_defer_idents(b, s->u.iff.cond);
        scan_defer_block(b, s->u.iff.then_blk);
        if (s->u.iff.else_stmt) {
            if (s->u.iff.else_stmt->kind == ST_IF)
                scan_defer_stmt(b, s->u.iff.else_stmt);
            else
                scan_defer_block(b, s->u.iff.else_stmt->u.block);
        }
        break;
    case ST_FOR_RANGE:
        scan_defer_idents(b, s->u.forr.start);
        scan_defer_idents(b, s->u.forr.end);
        scan_defer_block(b, s->u.forr.body);
        break;
    case ST_FOR_EACH:
        scan_defer_idents(b, s->u.foreach.iter);
        scan_defer_block(b, s->u.foreach.body);
        break;
    case ST_WHILE:
        scan_defer_idents(b, s->u.whilee.cond);
        scan_defer_block(b, s->u.whilee.body);
        break;
    case ST_RETURN: scan_defer_idents(b, s->u.ret); break;
    default: break;
    }
}

/* Branch outcomes are captured independently: each alternative starts from
 * the same pre-branch state, so a move in one arm cannot poison another.
 * Convergent marks (every surviving path moved/freed the same place) are
 * definite; mixed marks stay conservative "maybe" states. */
struct BranchOut {
    BVar *vars;
    Loan *loans;
    size_t nvars;
    size_t nloans;
    int diverged;
};

static BranchOut capture_branch(Borrow *b, size_t nvars)
{
    BranchOut o;
    memset(&o, 0, sizeof(o));
    o.nvars = nvars;
    o.vars = nvars ? malloc(nvars * sizeof(BVar)) : NULL;
    for (size_t i = 0; i < nvars; i++)
        o.vars[i] = b->vars.items[i];
    size_t nloans = b->loans.len;
    o.nloans = nloans;
    o.loans = nloans ? malloc(nloans * sizeof(Loan)) : NULL;
    if (nloans)
        memcpy(o.loans, b->loans.items, nloans * sizeof(Loan));
    o.diverged = 0;
    return o;
}

static void release_branch(BranchOut *o)
{
    free(o->vars);
    free(o->loans);
    o->vars = NULL;
    o->loans = NULL;
}

static void restore_branch(Borrow *b, BVar *base, size_t nvars,
                           Loan *base_loans, size_t nloans)
{
    b->vars.len = nvars;
    for (size_t i = 0; i < nvars; i++)
        b->vars.items[i] = base[i];
    b->loans.len = nloans;
    if (nloans)
        memcpy(b->loans.items, base_loans, nloans * sizeof(Loan));
}

static void record_fallback_return(Borrow *b, Expr *e)
{
    size_t nvars = b->vars.len;
    BranchOut success = capture_branch(b, nvars);
    check_return_escape(b, e->u.orelse.jump->u.ret);
    bx_expr(b, e->u.orelse.jump->u.ret);
    collect_cleanup_owners(b, 0, &e->failure_owners, &e->failure_owner_count);
    restore_branch(b, success.vars, nvars, success.loans, success.nloans);
    release_branch(&success);
}

static int holder_in_base(BVar *base, size_t nvars, const char *holder)
{
    for (size_t i = 0; i < nvars; i++)
        if (base[i].name == holder)
            return 1;
    return 0;
}

/* Check before discarding locals or combining branch exits. An outer
 * binding may keep a view only while its backing storage is still live. */
static void check_scope_escape(Borrow *b, size_t base)
{
    for (size_t i = 0; i < b->loans.len; i++) {
        Loan *loan = &b->loans.items[i];
        if (!loan->active || loan->last_use <= b->pos
            || !holder_in_base(b->vars.items, base, loan->holder))
            continue;
        BVar *root = var_find(b, loan->root);
        if (root && root >= b->vars.items + base)
            bfatal(E0512, loan->origin,
                   "borrowed data in '%s' outlives local '%s'",
                   loan->holder, loan->root);
    }
}

/* Leaving a nested scope/loop drops loans held by local bindings but keeps
 * loans an outer binding acquired while the nested region ran. */
static void keep_outer_loans(Borrow *b, BVar *base, size_t nvars)
{
    size_t w = 0;
    for (size_t i = 0; i < b->loans.len; i++) {
        Loan *l = &b->loans.items[i];
        if (l->active && holder_in_base(base, nvars, l->holder))
            b->loans.items[w++] = *l;
    }
    b->loans.len = w;
}

static int loan_same(const Loan *a, const Loan *b)
{
    return a->holder == b->holder && a->root == b->root
           && a->place == b->place && a->exclusive == b->exclusive;
}

static void merge_branch_loans(Borrow *b, BVar *base, size_t nvars,
                               BranchOut *outs, const int *live,
                               size_t nlive)
{
    size_t w = 0;
    for (size_t oi = 0; oi < nlive; oi++) {
        BranchOut *o = &outs[live[oi]];
        for (size_t i = 0; i < o->nloans; i++) {
            Loan *l = &o->loans[i];
            if (!l->active || !holder_in_base(base, nvars, l->holder))
                continue;
            int dup = 0;
            for (size_t j = 0; j < w; j++)
                if (loan_same(&b->loans.items[j], l)) {
                    dup = 1;
                    break;
                }
            if (dup)
                continue;
            if (w == b->loans.cap) {
                size_t cap = b->loans.cap ? b->loans.cap * 2 : 8;
                Loan *nl = realloc(b->loans.items, cap * sizeof(Loan));
                if (!nl)
                    fatal("out of memory");
                b->loans.items = nl;
                b->loans.cap = cap;
            }
            b->loans.items[w++] = *l;
        }
    }
    b->loans.len = w;
}

/* Merge captured alternatives into the running state.  A path that
 * returns/breaks contributes no marks, so only surviving paths matter. */
static void merge_branches(Borrow *b, BVar *base, size_t nvars,
                           size_t nbase_loans, BranchOut *outs, size_t nout)
{
    (void)nbase_loans;
    int *live = nout ? malloc(nout * sizeof(int)) : NULL;
    size_t nlive = 0;
    for (size_t i = 0; i < nout; i++)
        if (!outs[i].diverged)
            live[nlive++] = (int)i;
    if (nlive == 0) {
        free(live);
        return; /* unreachable fallthrough: keep the entry state */
    }
    for (size_t vi = 0; vi < nvars; vi++) {
        BVar merged = base[vi];
        int nmoved = 0;
        int nfreed = 0;
        int nconsumed = 0;
        int conditional = 0;
        int field_overflow = base[vi].field_tracking_overflow;
        for (size_t oi = 0; oi < nlive; oi++) {
            BVar *v = &outs[live[oi]].vars[vi];
            nconsumed += (v->moved || v->freed) ? 1 : 0;
            conditional |= v->maybe_moved || v->maybe_freed;
            field_overflow |= v->field_tracking_overflow;
            nmoved += v->moved ? 1 : 0;
            nfreed += v->freed ? 1 : 0;
        }
        if (!conditional && nmoved == (int)nlive && nfreed == 0) {
            merged.moved = 1;
            merged.freed = 0;
            merged.maybe_moved = 0;
            merged.maybe_freed = 0;
            merged.maybe_fields = 0;
            clear_moved_fields(&merged);
            clear_freed_fields(&merged);
        } else if (!conditional && nfreed == (int)nlive && nmoved == 0) {
            merged.moved = 0;
            merged.freed = 1;
            merged.maybe_moved = 0;
            merged.maybe_freed = 0;
            merged.maybe_fields = 0;
            clear_moved_fields(&merged);
            clear_freed_fields(&merged);
        } else {
            merged.moved = nmoved > 0;
            merged.freed = nfreed > 0;
            merged.maybe_moved = conditional || (nmoved > 0 && nmoved < (int)nlive);
            merged.maybe_freed = (nfreed > 0 && nfreed < (int)nlive);
            /* different branches can move vs free the same value: both
             * leave it uninitialized, so overwrite is still safe */
            if (!conditional && nconsumed == (int)nlive) {
                merged.maybe_moved = 0;
                merged.maybe_freed = 0;
            }
            clear_moved_fields(&merged);
            clear_freed_fields(&merged);
            merged.maybe_fields = 0;
            for (size_t oi = 0; oi < nlive; oi++) {
                BVar *v = &outs[live[oi]].vars[vi];
                for (size_t j = 0; j < v->nmoved_fields; j++) {
                    const char *f = v->moved_fields[j];
                    int nm = 0, nf = 0;
                    for (size_t oj = 0; oj < nlive; oj++) {
                        BVar *w = &outs[live[oj]].vars[vi];
                        nm += field_moved(w, f) ? 1 : 0;
                        nf += field_freed(w, f) ? 1 : 0;
                    }
                    if (nm + nf == (int)nlive && nf == 0) {
                        mark_field_moved(&merged, f);
                    } else if (nm + nf == (int)nlive && nm == 0) {
                        mark_field_freed(&merged, f);
                    } else {
                        merged.maybe_fields = 1;
                        mark_field_moved(&merged, f);
                    }
                }
                for (size_t j = 0; j < v->nfreed_fields; j++) {
                    const char *f = v->freed_fields[j];
                    int nm = 0, nf = 0;
                    for (size_t oj = 0; oj < nlive; oj++) {
                        BVar *w = &outs[live[oj]].vars[vi];
                        nm += field_moved(w, f) ? 1 : 0;
                        nf += field_freed(w, f) ? 1 : 0;
                    }
                    if (nm + nf == (int)nlive && nf == 0) {
                        mark_field_moved(&merged, f);
                    } else if (nm + nf == (int)nlive && nm == 0) {
                        mark_field_freed(&merged, f);
                    } else {
                        merged.maybe_fields = 1;
                        mark_field_freed(&merged, f);
                    }
                }
            }
        }
        merged.cleanup_proven_origin = 1;
        for (size_t oi = 0; oi < nlive; oi++) {
            BVar *v = &outs[live[oi]].vars[vi];
            merged.defer_used |= v->defer_used;
            merged.defer_cleanup_unknown |= v->defer_cleanup_unknown;
            merged.defer_free |= v->defer_free;
            merged.cleanup_proven_origin &= v->cleanup_proven_origin;
        }
        if (merged.moved || merged.freed) {
            merged.field_tracking_overflow = 0;
        } else if (field_overflow) {
            merged.field_tracking_overflow = 1;
            merged.maybe_fields = 1;
        }
        base[vi] = merged;
    }
    b->vars.len = nvars;
    for (size_t i = 0; i < nvars; i++)
        b->vars.items[i] = base[i];
    merge_branch_loans(b, base, nvars, outs, live, nlive);
    free(live);
}

static void merge_loop_exits(Borrow *b, BVar *base, size_t nvars,
                             BranchOut *entry, LoopFrame *frame,
                             BranchOut *fallthrough, int has_fallthrough)
{
    size_t nout = 1 + frame->nbreaks + (has_fallthrough ? 1 : 0);
    BranchOut *outs = calloc(nout, sizeof(*outs));
    if (!outs)
        fatal("out of memory");
    outs[0] = *entry;
    memset(entry, 0, sizeof(*entry));
    for (size_t i = 0; i < frame->nbreaks; i++)
        outs[1 + i] = frame->breaks[i];
    if (has_fallthrough) {
        outs[1 + frame->nbreaks] = *fallthrough;
        memset(fallthrough, 0, sizeof(*fallthrough));
    }
    merge_branches(b, base, nvars, outs[0].nloans, outs, nout);
    for (size_t i = 0; i < nout; i++)
        release_branch(&outs[i]);
    free(outs);
    free(frame->breaks);
    frame->breaks = NULL;
    frame->nbreaks = 0;
    frame->break_cap = 0;
}

/* The left operand has already run. Join the skipped and evaluated paths. */
static void bx_optional_expr(Borrow *b, Expr *e)
{
    if (!e)
        return;
    size_t nvars = b->vars.len;
    BranchOut base = capture_branch(b, nvars);
    BranchOut outs[2];
    outs[0] = capture_branch(b, nvars);
    bx_expr(b, e);
    outs[1] = capture_branch(b, nvars);
    merge_branches(b, base.vars, nvars, base.nloans, outs, 2);
    release_branch(&outs[1]);
    release_branch(&outs[0]);
    release_branch(&base);
}

/* Walk one alternative from the current (pre-branch) state. */
static BranchOut run_block_branch(Borrow *b, Block *body, size_t nvars)
{
    /* On a direct loop exit, later statements in the same iteration
     * cannot read a loop-local view. Retain outer and deferred loans. */
    if (b->loop_frame && body->stmts.len && b->loans.len) {
        Stmt *last = body->stmts.items[body->stmts.len - 1];
        if (last->kind == ST_CONTINUE || last->kind == ST_BREAK) {
            Borrow uses = {0};
            uses.pos = b->pos;
            note_use_block(&uses, body);
            uses.pos = b->pos;
            for (size_t i = 0; i < b->loans.len; i++) {
                Loan *loan = &b->loans.items[i];
                BVar *holder = var_find(b, loan->holder);
                if (!loan->active || !holder || holder->defer_used
                    || loan->last_use == LOOP_LOAN_END
                    || holder_in_base(b->loop_frame->base, b->loop_frame->nvars,
                                      loan->holder))
                    continue;
                loan->last_use = recorded_last_use(&uses, loan->holder);
            }
            free(uses.uses.items);
        }
    }
    int diverged = b_block(b, body);
    BranchOut o = capture_branch(b, nvars);
    o.diverged = diverged;
    return o;
}

static BranchOut run_stmt_branch(Borrow *b, Stmt *s, size_t nvars)
{
    int diverged = b_stmt(b, s);
    BranchOut o = capture_branch(b, nvars);
    o.diverged = diverged;
    return o;
}

static BranchOut run_arm(Borrow *b, MatchArm *a, size_t nvars)
{
    if (a->name && a->ty)
        var_add(b, a->name, a->ty, 0);
    int diverged = 0;
    if (a->jump)
        diverged = b_stmt(b, a->jump);
    else
        bx_expr(b, a->val);
    BranchOut o = capture_branch(b, nvars);
    o.diverged = diverged;
    return o;
}

static void walk_match(Borrow *b, Expr *m)
{
    bx_expr(b, m->u.match.scrutinee);
    size_t nvars = b->vars.len;
    size_t nloans = b->loans.len;
    BVar *base = nvars ? malloc(nvars * sizeof(BVar)) : NULL;
    Loan *base_loans = nloans ? malloc(nloans * sizeof(Loan)) : NULL;
    for (size_t i = 0; i < nvars; i++)
        base[i] = b->vars.items[i];
    if (nloans)
        memcpy(base_loans, b->loans.items, nloans * sizeof(Loan));
    size_t nout = m->u.match.arms.len;
    BranchOut *outs = nout ? malloc(nout * sizeof(BranchOut)) : NULL;
    for (size_t i = 0; i < nout; i++) {
        restore_branch(b, base, nvars, base_loans, nloans);
        outs[i] = run_arm(b, &m->u.match.arms.items[i], nvars);
    }
    restore_branch(b, base, nvars, base_loans, nloans);
    merge_branches(b, base, nvars, nloans, outs, nout);
    for (size_t i = 0; i < nout; i++)
        release_branch(&outs[i]);
    free(outs);
    free(base_loans);
    free(base);
}

/* NLL: loans whose holder's last lexical use precedes the current
 * statement position are dead. */
static void tick(Borrow *b)
{
    b->pos++;
    for (size_t i = 0; i < b->loans.len; i++)
        if (b->loans.items[i].active
            && b->loans.items[i].last_use < b->pos)
            b->loans.items[i].active = 0;
}

/* The borrow checker restores its entry snapshot after a loop. Until
 * cleanup has per-edge loop facts, never carry an outer binding's cleanup
 * proof across a loop. New owners declared inside the body can still
 * qualify at that body's fallthrough. */
static void invalidate_loop_cleanup(Borrow *b)
{
    for (size_t i = 0; i < b->vars.len; i++)
        b->vars.items[i].cleanup_proven_origin = 0;
}

static int loop_consumes_place(BVar *before, BVar *after)
{
    if ((!before->moved && after->moved)
        || (!before->freed && after->freed)
        || (!before->maybe_moved && after->maybe_moved)
        || (!before->maybe_freed && after->maybe_freed)
        || (!before->maybe_fields && after->maybe_fields))
        return 1;
    for (size_t i = 0; i < after->nmoved_fields; i++) {
        const char *field = after->moved_fields[i];
        if (!field_moved(before, field) && !field_freed(before, field))
            return 1;
    }
    for (size_t i = 0; i < after->nfreed_fields; i++) {
        const char *field = after->freed_fields[i];
        if (!field_freed(before, field) && !field_moved(before, field))
            return 1;
    }
    return 0;
}

static void check_loop_reinitialization(Borrow *b, BVar *base,
                                        size_t nvars, Span span)
{
    for (size_t i = 0; i < nvars && i < b->vars.len; i++)
        if (loop_consumes_place(&base[i], &b->vars.items[i]))
            bfatal(E0513, span,
                   "'%s' is moved or freed inside loop body without "
                   "reinitialization", base[i].name);
}

static int b_foreach(Borrow *b, Stmt *s)
{
    invalidate_loop_cleanup(b);
    bx_expr(b, s->u.foreach.iter);
    /* Both the iterable and any backing storage of a slice are live
     * until the loop ends, including a temporary returned by a call. */
    CallRootList roots = {0};
    Expr *iter = s->u.foreach.iter;
    push_call_root(&roots, resolve_root(b, iter), 0);
    if (iter->type && iter->type->kind == TY_SLICE)
        collect_view_roots(b, iter, &roots);
    for (size_t i = 0; i < roots.len; i++) {
        const char *root = roots.items[i].root;
        if (root_locked(b, root))
            continue;
        Loan l;
        memset(&l, 0, sizeof(l));
        l.holder = s->u.foreach.name;
        l.root = root;
        l.exclusive = 0;
        l.active = 1;
        l.last_use = LOOP_LOAN_END; /* outlives every statement position */
        l.place = roots.items[i].place;
        l.origin = iter->span;
        da_push(&b->loans, l);
    }
    free(roots.items);
    size_t nvars = b->vars.len;
    BVar *base = nvars ? malloc(nvars * sizeof(BVar)) : NULL;
    for (size_t i = 0; i < nvars; i++)
        base[i] = b->vars.items[i];
    BranchOut entry = capture_branch(b, nvars);
    var_add(b, s->u.foreach.name, s->u.foreach.ty, 0);
    size_t saved_loop_base = b->cleanup_loop_base;
    b->cleanup_loop_base = nvars;
    LoopFrame frame = {base, nvars, b->loop_frame, NULL, 0, 0};
    b->loop_frame = &frame;
    int diverged = b_block(b, s->u.foreach.body);
    b->loop_frame = frame.parent;
    b->cleanup_loop_base = saved_loop_base;
    BranchOut fallthrough = {0};
    if (!diverged) {
        keep_outer_loans(b, base, nvars);
        check_loop_reinitialization(b, base, nvars, s->span);
        fallthrough = capture_branch(b, nvars);
    }
    merge_loop_exits(b, base, nvars, &entry, &frame, &fallthrough,
                     !diverged);
    free(base);
    return 0;
}

/* Only direct accesses to an initialized local array can participate.
 * Match declaration spans as well as names to reject shadowed bindings. */
static const Stmt *copy_operand(Borrow *b, const Stmt *loop, const Expr *access)
{
    if (access->kind != EX_INDEX)
        return NULL;
    const Expr *base = access->u.index.base;
    const Expr *index = access->u.index.index;
    if (base->kind != EX_IDENT || index->kind != EX_IDENT ||
        !loop->span.start || index->resolved_decl.start != loop->span.start)
        return NULL;
    const BVar *v = var_find(b, base->u.ident);
    if (!v || v->is_param || !v->declaration || !v->declaration->span.start ||
        base->resolved_decl.start != v->declaration->span.start ||
        !v->declaration->u.let.init || v->declaration->u.let.init->kind != EX_ARR_LIT ||
        v->ty->kind != TY_ARRAY || v->ty->base->kind != TY_I32 ||
        loop->u.forr.end->u.ilit.v > v->ty->count)
        return NULL;
    return v->declaration;
}

/* The whole block must be one plain copy. No other access, address
 * observation, call, or change to the induction variable is possible. */
static void prove_array_copy(Borrow *b, Stmt *loop)
{
    const Expr *start = loop->u.forr.start;
    const Expr *end = loop->u.forr.end;
    const Block *body = loop->u.forr.body;
    /* EX_INT stores an unsigned magnitude. A negative bound is EX_UNARY
     * and must keep its checks. The final increment reaches end exactly. */
    if (loop->u.forr.ty->kind != TY_I32 || start->kind != EX_INT ||
        end->kind != EX_INT || start->u.ilit.v >= end->u.ilit.v ||
        end->u.ilit.v > INT32_MAX || body->stmts.len != 1 ||
        body->stmts.items[0]->kind != ST_EXPR)
        return;
    const Expr *e = body->stmts.items[0]->u.expr;
    if (e->kind != EX_ASSIGN || e->comp_op || e->assign_destroy)
        return;
    const Stmt *dst = copy_operand(b, loop, e->u.assign.lhs);
    const Stmt *src = copy_operand(b, loop, e->u.assign.rhs);
    if (dst && src && dst != src && dst->u.let.mut) {
        ArrayCopyProof *copy = zalloc(sizeof(*copy));
        *copy = (ArrayCopyProof){src, dst, (size_t)start->u.ilit.v, (size_t)end->u.ilit.v};
        loop->u.forr.copy = copy;
    }
}

static int b_range(Borrow *b, Stmt *s)
{
    invalidate_loop_cleanup(b);
    bx_expr(b, s->u.forr.start);
    bx_expr(b, s->u.forr.end);
    size_t nvars = b->vars.len;
    BVar *base = nvars ? malloc(nvars * sizeof(BVar)) : NULL;
    for (size_t i = 0; i < nvars; i++)
        base[i] = b->vars.items[i];
    BranchOut entry = capture_branch(b, nvars);
    var_add(b, s->u.forr.name, s->u.forr.ty, 0);
    size_t saved_loop_base = b->cleanup_loop_base;
    b->cleanup_loop_base = nvars;
    LoopFrame frame = {base, nvars, b->loop_frame, NULL, 0, 0};
    b->loop_frame = &frame;
    int diverged = b_block(b, s->u.forr.body);
    prove_array_copy(b, s);
    b->loop_frame = frame.parent;
    b->cleanup_loop_base = saved_loop_base;
    BranchOut fallthrough = {0};
    if (!diverged) {
        keep_outer_loans(b, base, nvars);
        check_loop_reinitialization(b, base, nvars, s->span);
        fallthrough = capture_branch(b, nvars);
    }
    merge_loop_exits(b, base, nvars, &entry, &frame, &fallthrough,
                     !diverged);
    free(base);
    return 0;
}

static int b_stmt(Borrow *b, Stmt *s)
{
    tick(b);
    switch (s->kind) {
    case ST_LET: {
        Expr *init = s->u.let.init;
        if (!init) {
            var_add(b, s->u.let.name, s->u.let.ty, s->u.let.mut);
            return 0;
        }
        if (init->kind == EX_UNARY && init->u.unary.op == TK_AMP) {
            /* named reference binding: loan held until its last use */
            check_borrow(b, init, init->borrow_mut);
            bx_borrow_operand(b, init->u.unary.e);
            var_add(b, s->u.let.name, s->u.let.ty, s->u.let.mut);
            const char *root = reborrow_root(b, init->u.unary.e);
            /* a plain field borrow is field-granular; a reborrow through an
             * existing reference keeps whole-binding granularity */
            const char *place = root ? NULL
                                     : place_field_name(init->u.unary.e);
            if (!root)
                root = resolve_root(b, init->u.unary.e);
            if (!root && indexed_slice(init->u.unary.e)) {
                bind_view_loans(b, s->u.let.name, init, 1);
                return 0;
            }
            if (root && s->u.let.ty
                && (s->u.let.ty->kind == TY_REF
                    || s->u.let.ty->kind == TY_MUTREF)) {
                size_t source_loan_count = b->loans.len;
                Loan l;
                memset(&l, 0, sizeof(l));
                l.holder = s->u.let.name;
                l.root = root;
                l.place = place;
                l.exclusive = init->borrow_mut;
                l.active = 1;
                l.last_use = recorded_last_use(b, s->u.let.name);
                da_push(&b->loans, l);

                /* If the place is itself a view/reference holder, the
                 * element/field reference also depends on its backing roots. */
                for (size_t i = 0; i < source_loan_count; i++) {
                    Loan inherited = b->loans.items[i];
                    if (!inherited.active || inherited.holder != root)
                        continue;
                    inherited.holder = s->u.let.name;
                    inherited.last_use = recorded_last_use(b, s->u.let.name);
                    if (init->borrow_mut)
                        inherited.exclusive = 1;
                    da_push(&b->loans, inherited);
                }
            }
            return 0;
        }
        if (init->kind == EX_IDENT) {
            BVar *src = var_find(b, init->u.ident);
            if (src && (src->ty->kind == TY_REF
                        || src->ty->kind == TY_MUTREF)) {
                Type *lt = s->u.let.ty ? s->u.let.ty : init->type;
                TypeKind sk = src->ty->kind;
                if (sk == TY_MUTREF) {
                    /* &mut T moves; its loan follows the new owner */
                    if (src->moved)
                        bfatal(E0503, init->span, "use of moved value '%s'",
                               src->name);
                    size_t nloans = b->loans.len;
                    for (size_t i = 0; i < nloans; i++) {
                        Loan *l = &b->loans.items[i];
                        if (l->active && l->holder == src->name) {
                            l->holder = s->u.let.name;
                            l->last_use = recorded_last_use(b,
                                                            s->u.let.name);
                        }
                    }
                    src->moved = 1;
                }
                var_add(b, s->u.let.name, lt, s->u.let.mut);
                if (sk == TY_REF) {
                    /* shared references are Copy: copy the loan too */
                    size_t nloans = b->loans.len;
                    for (size_t i = 0; i < nloans; i++) {
                        Loan copy = b->loans.items[i];
                        if (!copy.active || copy.holder != src->name)
                            continue;
                        copy.holder = s->u.let.name;
                        copy.last_use = recorded_last_use(b,
                                                          s->u.let.name);
                        da_push(&b->loans, copy);
                    }
                }
                return 0;
            }
        }
        BVar *source = init->kind == EX_IDENT ? var_find(b, init->u.ident) : NULL;
        int source_live = source && source->cleanup_proven_origin &&
                          source->declaration && !source->declaration->cleanup_address_taken &&
                          !source->moved && !source->freed &&
                          !source->maybe_moved && !source->maybe_freed &&
                          !source->maybe_fields && !source->nmoved_fields &&
                          !source->nfreed_fields;
        bx_expr(b, init);
        int transferred = source_live && source->moved;
        Type *lt = s->u.let.ty ? s->u.let.ty : init->type;
        BVar *local = var_add(b, s->u.let.name, lt, s->u.let.mut);
        local->declaration = s;
        local->cleanup_proven_origin = transferred || cleanup_proven_initializer(init);
        if (lt && type_contains_view(b, lt, 0))
            bind_view_loans(b, s->u.let.name, init, 1);
        return 0;
    }
    case ST_DEFER:
        /* deferred cleanups run at scope exit; their uses must not block
         * earlier borrows, but they pin the resource against moves */
        scan_defer_stmt(b, s->u.defer);
        return 0;
    case ST_IF: {
        bx_expr(b, s->u.iff.cond);
        size_t nvars = b->vars.len;
        size_t nloans = b->loans.len;
        BVar *base = nvars ? malloc(nvars * sizeof(BVar)) : NULL;
        Loan *base_loans = nloans ? malloc(nloans * sizeof(Loan)) : NULL;
        for (size_t i = 0; i < nvars; i++)
            base[i] = b->vars.items[i];
        if (nloans)
            memcpy(base_loans, b->loans.items, nloans * sizeof(Loan));
        BranchOut outs[2];
        restore_branch(b, base, nvars, base_loans, nloans);
        outs[0] = run_block_branch(b, s->u.iff.then_blk, nvars);
        restore_branch(b, base, nvars, base_loans, nloans);
        if (s->u.iff.else_stmt) {
            if (s->u.iff.else_stmt->kind == ST_IF)
                outs[1] = run_stmt_branch(b, s->u.iff.else_stmt, nvars);
            else
                outs[1] = run_block_branch(b, s->u.iff.else_stmt->u.block,
                                           nvars);
        } else {
            outs[1] = capture_branch(b, nvars);
            outs[1].diverged = 0;
        }
        restore_branch(b, base, nvars, base_loans, nloans);
        merge_branches(b, base, nvars, nloans, outs, 2);
        release_branch(&outs[0]);
        release_branch(&outs[1]);
        free(base_loans);
        free(base);
        return outs[0].diverged && outs[1].diverged;
    }
    case ST_WHILE: {
        invalidate_loop_cleanup(b);
        bx_expr(b, s->u.whilee.cond);
        size_t nvars = b->vars.len;
        BVar *base = nvars ? malloc(nvars * sizeof(BVar)) : NULL;
        for (size_t i = 0; i < nvars; i++)
            base[i] = b->vars.items[i];
        BranchOut entry = capture_branch(b, nvars);
        size_t saved_loop_base = b->cleanup_loop_base;
        b->cleanup_loop_base = nvars;
        LoopFrame frame = {base, nvars, b->loop_frame, NULL, 0, 0};
        b->loop_frame = &frame;
        int diverged = b_block(b, s->u.whilee.body);
        b->loop_frame = frame.parent;
        b->cleanup_loop_base = saved_loop_base;
        BranchOut fallthrough = {0};
        if (!diverged) {
            keep_outer_loans(b, base, nvars);
            /* Consuming an outer value without restoring it poisons the
             * next iteration, including partial field releases. */
            check_loop_reinitialization(b, base, nvars, s->span);
            fallthrough = capture_branch(b, nvars);
        }
        merge_loop_exits(b, base, nvars, &entry, &frame, &fallthrough,
                         !diverged);
        free(base);
        return 0;
    }
    case ST_RETURN: {
        check_return_escape(b, s->u.ret);
        bx_expr(b, s->u.ret);
        collect_cleanup_owners(b, 0, &s->exit_owners, &s->exit_owner_count);
        return 1;
    }
    case ST_BREAK:
    case ST_CONTINUE:
        if (b->loop_frame)
            check_scope_escape(b, b->loop_frame->nvars);
        if (b->loop_frame && s->kind == ST_CONTINUE) {
            check_loop_reinitialization(b, b->loop_frame->base,
                                        b->loop_frame->nvars, s->span);
        } else if (b->loop_frame) {
            LoopFrame *frame = b->loop_frame;
            if (frame->nbreaks == frame->break_cap) {
                size_t cap = frame->break_cap ? frame->break_cap * 2 : 4;
                BranchOut *next = realloc(frame->breaks,
                                          cap * sizeof(*next));
                if (!next)
                    fatal("out of memory");
                frame->breaks = next;
                frame->break_cap = cap;
            }
            frame->breaks[frame->nbreaks++] = capture_branch(b, frame->nvars);
        }
        collect_cleanup_owners(b, b->cleanup_loop_base,
                               &s->exit_owners, &s->exit_owner_count);
        return 1;
    case ST_FOR_RANGE:
        return b_range(b, s);
    case ST_FOR_EACH:
        return b_foreach(b, s);
    case ST_EXPR:
        bx_expr(b, s->u.expr);
        return 0;
    case ST_BLOCK: {
        size_t nvars = b->vars.len;
        int diverged = b_block(b, s->u.block);
        keep_outer_loans(b, b->vars.items, nvars);
        b->vars.len = nvars;
        return diverged;
    }
    }
    return 0;
}

static int b_block(Borrow *b, Block *blk)
{
    size_t base = b->vars.len;
    int diverged = 0;
    for (size_t i = 0; i < blk->stmts.len; i++) {
        if (diverged)
            break; /* unreachable after a jump */
        diverged = b_stmt(b, blk->stmts.items[i]);
    }
    blk->fallthrough_owners = NULL;
    blk->fallthrough_owner_count = 0;
    if (!diverged) {
        check_scope_escape(b, base);
        collect_cleanup_owners(b, base, &blk->fallthrough_owners,
                               &blk->fallthrough_owner_count);
    }
    return diverged;
}

static void borrow_fn(Borrow *b, Decl *d)
{
    b->vars.len = 0;
    b->loans.len = 0;
    b->pos = 0;
    b->uses.len = 0;
    /* NLL pre-scan: last lexical use of every name precedes the checks */
    note_use_block(b, d->u.fn.body);
    b->pos = 0;
    b->vars.len = 0;
    for (size_t i = 0; i < d->u.fn.params.len; i++) {
        Param *pm = &d->u.fn.params.items[i];
        BVar *bv = var_add(b, pm->name, pm->ty, 0);
        bv->is_param = 1;
    }
    b_block(b, d->u.fn.body);
}

static void borrow_test(Borrow *b, Decl *d)
{
    b->vars.len = 0;
    b->loans.len = 0;
    b->pos = 0;
    b->uses.len = 0;
    note_use_block(b, d->u.test.body);
    b->pos = 0;
    b->vars.len = 0;
    b_block(b, d->u.test.body);
}

void borrow_check(Program *prog)
{
    Borrow *b = zalloc(sizeof(Borrow));
    b->prog = prog;
    for (size_t i = 0; i < prog->decls.len; i++) {
        Decl *d = prog->decls.items[i];
        if (d->kind == DL_FN && d->u.fn.tparams.len == 0
            && !sema_skip_hosted_decl(prog, d))
            borrow_fn(b, d);
        if (d->kind == DL_TEST)
            borrow_test(b, d);
    }
}
