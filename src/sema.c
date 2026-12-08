Warning: truncated output (original token count: 34995)
Total output lines: 3539

/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 entropiee and contributors
 */

#include "sema.h"
#include "cimport.h"
#include "modules.h"
#include "diag.h"

#include <ctype.h>
#include <stdbool.h>

typedef enum SymKind { SYM_VAR, SYM_FN, SYM_NS, SYM_TYPE } SymKind;

typedef struct Sym {
    const char *name;
    SymKind kind;
    Span span;
    Type *type;      /* variable type, alias type, or struct type */
    int mut;
    int read_count;  /* reads of a SYM_VAR; 0 at declaration */
    DA(Param) params; /* function signature */
    Type *ret;
    CHeader *hdr;     /* imported C namespace members */
    int is_zov;       /* namespace of a loaded .zov module */
    const char *modname; /* owning module for a private C alias */
    StrList zsyms;    /* exported symbol names of the module */
    StrList ztargets; /* registered spellings for ns call rewrites */
    const char *alias_to; /* module-scope alias: the registered name */
    int is_template;  /* generic decl, checked only via instantiation */
    Decl *decl;       /* owning decl for templates */
} Sym;

typedef struct Scope {
    struct Scope *parent;
    DA(Sym) syms;
} Scope;

typedef struct Sema {
    Scope *scope;
    Type *fn_ret;
    int loop_depth;
    int has_main;
    int inst_depth; /* nested generic instantiations; guards recursive types */
    Program *prog;
    DA(struct Meth) methods;
    DA(Sym) modc;      /* module-private C header aliases */
    DA(Sym) modtypes;  /* module-private Zov type declarations */
    const char *curmod; /* module whose body/signature is being checked */
} Sema;

typedef struct Meth {
    const char *sname; /* struct template name: Vec, Point */
    const char *mname; /* method name as written: push */
    Sym sym; /* stored by value: the scope array reallocs */
} Meth;

static void push_scope(Sema *se)
{
    Scope *s = zalloc(sizeof(Scope));
    s->parent = se->scope;
    se->scope = s;
}

static void pop_scope(Sema *se)
{
    for (size_t i = 0; i < se->scope->syms.len; i++) {
        Sym *s = &se->scope->syms.items[i];
        if (s->kind != SYM_VAR || s->read_count > 0 || !s->name)
            continue;
        if (s->name[0] == '_')
            continue;
        char help[256];
        snprintf(help, sizeof(help), "prefix with an underscore to "
                 "silence: '_%s'", s->name);
        Diagnostic d;
        memset(&d, 0, sizeof(d));
        d.severity = DIAG_WARN;
        d.code = "W0001";
        char msg[256];
        snprintf(msg, sizeof(msg), "unused variable '%s'", s->name);
        d.message = msg;
        d.primary.file = s->span.file;
        d.primary.line = (int)s->span.line;
        d.primary.col = (int)s->span.col;
        d.primary.len = 1;
        d.primary.src_ptr = s->span.start;
        d.help = help;
        diag_emit(&d);
    }
    se->scope = se->scope->parent;
}

static Sym *scope_find(Scope *sc, const char *name)
{
    for (Scope *s = sc; s; s = s->parent)
        for (size_t i = s->syms.len; i > 0; i--)
            if (s->syms.items[i - 1].name == name)
                return &s->syms.items[i - 1];
    return NULL;
}

static void scope_add(Sema *se, Sym sym)
{
    for (size_t i = se->scope->syms.len; i > 0; i--)
        if (se->scope->syms.items[i - 1].name == sym.name)
            fatal_at(E0409, sym.span, "duplicate definition of '%s'", sym.name);
    da_push(&se->scope->syms, sym);
}

static void note_resolved_symbol(Expr *e, const Sym *sym)
{
    if (!e || !sym)
        return;
    e->resolved_name = sym->name;
    e->resolved_decl = sym->span;
    e->resolved_kind = (int)sym->kind + 1;
    e->resolved_mutable = sym->mut;
}

static Type *check_expr(Sema *se, Expr *e, Type *hint);
static void check_stmt(Sema *se, Stmt *s);
static void check_block(Sema *se, Block *b);

/* Field lists live on the decl, not the Type, so literals and field
 * access resolve through the owning DL_TYPE. */
static Decl *find_struct_decl(Sema *se, const char *name)
{
    for (size_t i = 0; i < se->prog->decls.len; i++) {
        Decl *d = se->prog->decls.items[i];
        if (d->kind == DL_TYPE && zstr_eq(d->u.type.name, name)
            && !d->u.type.alias_ty && d->u.type.tparams.len == 0)
            return d;
    }
    return NULL;
}

/* std::mem::drop is an explicit destruction point.  Its generic
 * declaration exists so module resolution registers it, but codegen
 * lowers each call against the concrete argument type. */
static int is_mem_drop_target(Sema *se, const char *target)
{
    for (size_t i = 0; i < se->prog->decls.len; i++) {
        Decl *d = se->prog->decls.items[i];
        if (d->kind != DL_FN || !d->regname || d->regname != target)
            continue;
        return d->modname && zstr_eq(d->modname, "mem")
               && zstr_eq(d->u.fn.name, "drop") && !d->u.fn.recv;
    }
    return 0;
}

/* mem::drop consumes a place: the value stays in storage but the
 * resources it owns are released. */
static int drop_place_kind(Expr *e)
{
    return e->kind == EX_IDENT || e->kind == EX_FIELD
           || e->kind == EX_INDEX || e->kind == EX_DEREF;
}

/* Dropping through &T/&mut T cannot update the borrower's bookkeeping:
 * the owner would still appear initialized and could free twice.  Raw
 * pointer dereferences stay in the unchecked domain. */
static int drop_through_reference(Expr *e)
{
    while (e) {
        if (e->kind == EX_FIELD) {
            e = e->u.field.base;
            continue;
        }
        if (e->kind == EX_INDEX) {
            e = e->u.index.base;
            continue;
        }
        break;
    }
    if (!e)
        return 0;
    if (e->kind == EX_DEREF)
        return e->u.deref->type
               && (e->u.deref->type->kind == TY_REF
                   || e->u.deref->type->kind == TY_MUTREF);
    if (e->kind == EX_IDENT && e->type)
        return e->type->kind == TY_REF || e->type->kind == TY_MUTREF;
    return 0;
}

/* A type that contains itself by value has infinite size.  Pointers,
 * slices, references, and owned String (which stores a pointer) break
 * the cycle; arrays, unions, and aliases do not. */
typedef struct CycCtx {
    Sema *se;
    const char *path[64];
    int alias_path[64]; /* path[i] was entered through a type alias */
    int npath;
} CycCtx;

static Decl *find_type_decl_any(Sema *se, const char *name)
{
    for (size_t i = 0; i < se->prog->decls.len; i++) {
        Decl *d = se->prog->decls.items[i];
        if (d->kind == DL_TYPE && d->u.type.tparams.len == 0
            && !d->u.type.is_enum && zstr_eq(d->u.type.name, name))
            return d;
    }
    return NULL;
}

/* Renders the active path from `from` plus the repeated name. */
static const char *cycle_chain(CycCtx *c, int from, const char *again)
{
    static char buf[512];
    size_t off = 0;
    buf[0] = '\0';
    for (int i = from; i < c->npath && off + 4 < sizeof(buf); i++)
        off += (size_t)snprintf(buf + off, sizeof(buf) - off, "%s -> ",
                                c->path[i]);
    snprintf(buf + off, sizeof(buf) - off, "%s", again);
    return buf;
}

static void cyc_walk_type(CycCtx *c, Type *t, Span span);

static void cyc_walk_decl(CycCtx *c, Decl *d, Span span)
{
    for (int i = 0; i < c->npath; i++) {
        if (!zstr_eq(c->path[i], d->u.type.name))
            continue;
        int all_alias = d->u.type.alias_ty != NULL;
        for (int j = i; j < c->npath; j++)
            if (!c->alias_path[j])
                all_alias = 0;
        if (all_alias)
            fatal_at(E0416, span, "type alias cycle: %s",
                     cycle_chain(c, i, d->u.type.name));
        fatal_at(E0410, span,
                 "recursive type '%s' has infinite size: %s; "
                 "use a pointer or slice", d->u.type.name,
                 cycle_chain(c, i, d->u.type.name));
    }
    if (c->npath >= 60)
        fatal_at(E0805, d->u.type.name ? span : span,
                 "type nesting is too deep");
    c->alias_path[c->npath] = d->u.type.alias_ty != NULL;
    c->path[c->npath++] = d->u.type.name;
    if (d->u.type.alias_ty) {
        cyc_walk_type(c, d->u.type.alias_ty, span);
    } else {
        for (size_t i = 0; i < d->u.type.fields.len; i++) {
            Field *f = &d->u.type.fields.items[i];
            cyc_walk_type(c, f->ty, f->span);
        }
    }
    c->npath--;
}

static void cyc_walk_type(CycCtx *c, Type *t, Span span)
{
    if (!t)
        return;
    switch (t->kind) {
    case TY_ARRAY:
        cyc_walk_type(c, t->base, span);
        break;
    case TY_UNION:
        /* name the union in the chain: S -> (S | !void) -> S */
        for (size_t k = 0; k < t->members.len; k++) {
            Type *m = t->members.items[k];
            while (m && m->kind == TY_ARRAY)
                m = m->base;
            if (!m || m->kind != TY_STRUCT || !m->name
                || zstr_eq(m->name, "String"))
                continue;
            for (int i = 0; i < c->npath; i++) {
                if (!zstr_eq(c->path[i], m->name))
                    continue;
                char chain[512];
                size_t off = 0;
                for (int j = i; j < c->npath && off + 4 < sizeof(chain); j++)
                    off += (size_t)snprintf(chain + off, sizeof(chain) - off,
                                            "%s -> ", c->path[j]);
                snprintf(chain + off, sizeof(chain) - off, "%s -> %s",
                         type_spelling(t), m->name);
                fatal_at(E0410, span,
                         "recursive type '%s' has infinite size: %s; "
                         "use a pointer or slice", m->name, chain);
            }
        }
        for (size_t k = 0; k < t->members.len; k++)
            cyc_walk_type(c, t->members.items[k], span);
        break;
    case TY_STRUCT: {
        /* owned String stores a heap pointer, so it never nests */
        if (!t->name || zstr_eq(t->name, "String"))
            return;
        Decl *d = find_type_decl_any(c->se, t->name);
        if (d)
            cyc_walk_decl(c, d, span);
        break;
    }
    default:
        break; /* pointers, slices, references, scalars stop the cycle */
    }
}

static void check_all_type_cycles(Sema *se)
{
    CycCtx c;
    memset(&c, 0, sizeof(c));
    c.se = se;
    for (size_t i = 0; i < se->prog->decls.len; i++) {
        Decl *d = se->prog->decls.items[i];
        if (d->kind != DL_TYPE || d->u.type.is_enum
            || d->u.type.tparams.len > 0)
            continue;
        c.npath = 0;
        cyc_walk_decl(&c, d, d->span);
    }
}

static Type *unknown(void)
{
    return type_prim(TY_UNKNOWN);
}

static int is_unknown(Type *t)
{
    return t && t->kind == TY_UNKNOWN;
}

/* Owned string: a compiler-known resource struct.  The declaration is
 * injected once per program so `String` is available without an import. */
static int is_string_type(Type *t)
{
    return t && t->kind == TY_STRUCT && t->name
           && zstr_eq(t->name, "String");
}

static int is_stringish(Type *t)
{
    return t && (t->kind == TY_STR || is_string_type(t));
}

/* True when copying this value bitwise aliases owned storage.  Used to
 * stop Vec.get/Map.get from handing out a second owner of a resource. */
static int type_owns_resource(Sema *se, Type *t, int depth)
{
    if (!t || depth > 8)
        return 0;
    switch (t->kind) {
    case TY_MUTREF:
        return 1;
    case TY_STRUCT: {
        if (is_string_type(t))
            return 1;
        Decl *d = find_struct_decl(se, t->name);
        if (!d)
            return 0;
        if (d->u.type.is_resource)
            return 1;
        for (size_t i = 0; i < d->u.type.fields.len; i++)
            if (type_owns_resource(se, d->u.type.fields.items[i].ty,
                                   depth + 1))
                return 1;
        return 0;
    }
    case TY_UNION:
        for (size_t i = 0; i < t->members.len; i++)
            if (type_owns_resource(se, t->members.items[i], depth + 1))
                return 1;
        return 0;
    default:
        return 0;
    }
}

/* Indexed places on arrays and slices are shared storage: moving an owned
 * element out would leave the container responsible for a value it no longer
 * owns, which is a double-free waiting to happen.  Borrowing and overwriting
 * stay available because they preserve exactly one owner. */
static int indexed_owned_place(Sema *se, Expr *e)
{
    while (e && e->kind == EX_FIELD)
        e = e->u.field.base;
    if (!e || e->kind != EX_INDEX || !e->type
        || !type_owns_resource(se, e->type, 0))
        return 0;
    Type *bt = e->u.index.base->type;
    return bt && (bt->kind == TY_ARRAY || bt->kind == TY_SLICE);
}

static void reject_indexed_move(Sema *se, Expr *e)
{
    if (!indexed_owned_place(se, e))
        return;
    fatal_at(E0518, e->span,
             "cannot move an owned element out of an indexed place; "
             "borrow it with '&arr[i]' or transfer it with a container API");
}

static void install_builtin_string(Program *prog)
{
    for (size_t i = 0; i < prog->decls.len; i++) {
        Decl *d = prog->decls.items[i];
        if (d->kind == DL_TYPE && zstr_eq(d->u.type.name, "String"))
            return;
    }
    Span sp;
    memset(&sp, 0, sizeof(sp));
    Decl *d = decl_new(DL_TYPE, sp);
    d->u.type.name = str_intern_c("String");
    d->u.type.is_resource = 1;
    Field data;
    memset(&data, 0, sizeof(data));
    data.name = str_intern_c("data");
    data.ty = type_ptr(type_prim(TY_U8), 1);
    da_push(&d->u.type.fields, data);
    Field len;
    memset(&len, 0, sizeof(len));
    len.name = str_intern_c("len");
    len.ty = type_prim(TY_USIZE);
    da_push(&d->u.type.fields, len);
    Field cap;
    memset(&cap, 0, sizeof(cap));
    cap.name = str_intern_c("cap");
    cap.ty = type_prim(TY_USIZE);
    da_push(&d->u.type.fields, cap);
    da_push(&prog->decls, d);
}

static int is_ptrish(Type *t)
{
    return t && (t->kind == TY_PTR || t->kind == TY_REF
                 || t->kind == TY_MUTREF);
}

/* *T widen…27995 tokens truncated…  // #[must_use]: dropping an error-carrying union is a hard error.
        // Assignment keeps the value alive in its destination, so it is not
        // a drop even when the destination is an error-carrying union.
        if (t && s->u.expr->kind != EX_ASSIGN
            && (t->kind == TY_ERR
                || (t->kind == TY_UNION && union_has_error(t))))
            fatal_at(E0704, s->span,
                     "error-typed value must be handled: use '?', 'match', "
                     "or 'let _ = ...'");
        break;
    }
    case ST_BLOCK:
        push_scope(se);
        check_block(se, s->u.block);
        pop_scope(se);
        break;
    }
}

static void check_block(Sema *se, Block *b)
{
    for (size_t i = 0; i < b->stmts.len; i++)
        check_stmt(se, b->stmts.items[i]);
}

static void register_decl(Sema *se, Decl *d)
{
    if (d->registered)
        return; /* pass-1 iterates a list instantiations append to */
    d->registered = 1;
    /* instantiations register while a body check holds a local scope;
     * all decls must land in the global scope */
    Scope *saved = se->scope;
    while (se->scope->parent)
        se->scope = se->scope->parent;
    switch (d->kind) {
    case DL_TEST:
        break; /* test bodies carry no global symbols */
    case DL_USE: {
        if (d->u.use.zsyms.len > 0) {
            /* loaded .zov module: members resolve to global symbols */
            Sym *prior = scope_find(se->scope, d->u.use.alias);
            if (prior && prior->kind == SYM_NS)
                break; /* diamond import: namespace already registered */
            Sym sym;
            memset(&sym, 0, sizeof(sym));
            sym.name = d->u.use.alias;
            sym.kind = SYM_NS;
            sym.span = d->span;
            sym.is_zov = 1;
            sym.zsyms = d->u.use.zsyms;
            sym.ztargets = d->u.use.ztargets;
            scope_add(se, sym);
            /* the full path (std::io) resolves to the same members, so
             * std::io::println works without the alias */
            const char *full = str_intern_c(d->u.use.path);
            if (full != sym.name && !scope_find(se->scope, full)) {
                Sym full_sym = sym;
                full_sym.name = full;
                scope_add(se, full_sym);
            }
            break;
        }
        if (!d->u.use.is_c_header)
            return; /* std module paths carry no symbols */
        Sym *prior = scope_find(se->scope, d->u.use.alias);
        CHeader *h = cimport_header(d->u.use.path, 1);
        if (!h)
            h = cimport_header(d->u.use.path, 0);
        if (!h)
            fatal_at(E0303, d->span, "cannot import C header '%s'", d->u.use.path);
        if (prior && prior->kind == SYM_NS && prior->hdr) {
            /* same alias over different headers: merge member tables */
            for (size_t i = 0; i < h->members.len; i++) {
                CMember *m = &h->members.items[i];
                if (!cimport_find(prior->hdr, m->name)) {
                    CMember copy = *m;
                    da_push(&prior->hdr->members, copy);
                }
            }
            break;
        }
        Sym sym;
        memset(&sym, 0, sizeof(sym));
        sym.name = d->u.use.alias;
        sym.kind = SYM_NS;
        sym.span = d->span;
        sym.hdr = h;
        /* a C alias declared inside a module is private to that module:
         * keep it out of the global scope so importers cannot see it */
        sym.modname = d->modname;
        if (d->modname) {
            int dup = 0;
            for (size_t i = 0; i < se->modc.len; i++)
                if (se->modc.items[i].modname == d->modname
                    && se->modc.items[i].name == sym.name)
                    dup = 1;
            if (!dup)
                da_push(&se->modc, sym);
            break;
        }
        scope_add(se, sym);
        break;
    }
    case DL_TYPE: {
        Sym sym;
        memset(&sym, 0, sizeof(sym));
        sym.name = d->u.type.name;
        sym.kind = SYM_TYPE;
        sym.span = d->span;
        sym.modname = d->modname;
        sym.is_template = d->u.type.tparams.len > 0;
        sym.decl = d;
        if (d->u.type.alias_ty) {
            Type *r = resolve_type(se, d->u.type.alias_ty);
            if (r->kind == TY_ERR) {
                /* type Name = !T: clone with the name for variant identity */
                sym.type = type_err(d->u.type.name, r->base);
                sym.type->is_error = 1;
            } else {
                sym.type = r;
            }
        } else if (d->u.type.is_enum) {
            /* enums are Copy scalars keyed by their declaration name */
            Type *e = zalloc(sizeof(Type));
            e->kind = TY_ENUM;
            e->name = d->u.type.name;
            sym.type = e;
        } else if (sym.is_template) {
            /* generic struct template: instantiated on first Type[T] use */
            sym.type = NULL;
        } else {
            for (size_t i = 0; i < d->u.type.fields.len; i++)
                d->u.type.fields.items[i].ty =
                    resolve_type(se, d->u.type.fields.items[i].ty);
            for (size_t i = 0; i < d->u.type.fields.len; i++) {
                TypeKind fk = d->u.type.fields.items[i].ty->kind;
                if (fk == TY_REF || fk == TY_MUTREF)
                    fatal_at(E0605, d->u.type.fields.items[i].span,
                             "borrowed reference cannot be stored in struct "
                             "field; use an owned value or *T");
            }
            sym.type = type_struct(d->u.type.name);
            if (d->u.type.is_resource)
                sym.type->is_move = 1;
        }
        if (d->modname && !d->exported) {
            da_push(&se->modtypes, sym);
            break;
        }
        scope_add(se, sym);
        break;
    }
    case DL_FN: {
        Sym sym;
        memset(&sym, 0, sizeof(sym));
        /* module fns register mangled; methods keep their plain names */
        if (d->modname && d->regname && !d->u.fn.recv)
            sym.name = d->regname;
        else
            sym.name = d->u.fn.name;
        sym.kind = SYM_FN;
        sym.span = d->span;
        sym.decl = d;
        if (!d->regname)
            d->regname = sym.name;
        int is_method = d->u.fn.recv != NULL;
        if (is_method && !d->u.fn.sname)
            fatal_at(E0414, d->span, "method registration requires a struct name");
        if (is_method) {
            /* template methods keep their receiver unresolved until the
             * call site supplies concrete struct args */
            StrList rtps = {0};
            collect_recv_tparams(se, d->u.fn.recv->ty, &rtps);
            if (rtps.len > 0) {
                for (size_t i = 0; i < rtps.len; i++)
                    da_push(&d->u.fn.tparams, rtps.items[i]);
            } else {
                d->u.fn.recv->ty = resolve_type(se, d->u.fn.recv->ty);
            }
            /* receiver rides as the first parameter for uniform calls */
            {
                if (d->u.fn.params.len >= d->u.fn.params.cap) {
                    size_t cap = d->u.fn.params.cap
                                     ? d->u.fn.params.cap * 2 : 4;
                    Param *np = realloc(d->u.fn.params.items,
                                        cap * sizeof(Param));
                    if (!np)
                        fatal("out of memory");
                    d->u.fn.params.items = np;
                    d->u.fn.params.cap = cap;
                }
                memmove(d->u.fn.params.items + 1, d->u.fn.params.items,
                        d->u.fn.params.len * sizeof(Param));
                d->u.fn.params.items[0] = *d->u.fn.recv;
                d->u.fn.params.len++;
            }
        }
        sym.is_template = d->u.fn.tparams.len > 0;
        if (!sym.is_template && d->u.fn.tparams.len == 0 && !is_method) {
            for (size_t i = 0; i < d->u.fn.params.len; i++)
                d->u.fn.params.items[i].ty =
                    resolve_type(se, d->u.fn.params.items[i].ty);
            d->u.fn.ret = resolve_type(se, d->u.fn.ret);
        } else if (!sym.is_template && is_method) {
            /* non-template method: params (incl. recv) resolve now, but
             * the ret may reference the struct only */
            for (size_t i = 0; i < d->u.fn.params.len; i++)
                d->u.fn.params.items[i].ty =
                    resolve_type(se, d->u.fn.params.items[i].ty);
            d->u.fn.ret = resolve_type(se, d->u.fn.ret);
        }
        if (!sym.is_template) {
            sym.params.items = d->u.fn.params.items;
            sym.params.len = d->u.fn.params.len;
            sym.params.cap = d->u.fn.params.cap;
            sym.ret = d->u.fn.ret;
        }
        scope_add(se, sym);
        Sym *reg = scope_find(se->scope, sym.name);
        if (is_method && reg) {
            Meth m;
            m.sname = d->u.fn.sname;
            m.mname = d->u.fn.mname;
            m.sym = *reg; /* copy: scope storage reallocs */
            da_push(&se->methods, m);
        }
        if (zstr_eq(d->u.fn.name, "main")) {
            se->has_main = 1;
            if (d->u.fn.params.len != 0)
                fatal_at(E0411, d->span, "'main' must take no parameters");
        }
        break;
    }
    }
    se->scope = saved;
}

static void check_fn(Sema *se, Decl *d)
{
    push_scope(se);
    for (size_t i = 0; i < d->u.fn.params.len; i++) {
        Param *pm = &d->u.fn.params.items[i];
        Sym sym;
        memset(&sym, 0, sizeof(sym));
        sym.name = pm->name;
        sym.kind = SYM_VAR;
        sym.span = pm->span;
        sym.type = pm->ty;
        sym.mut = 0; /* parameters are immutable in v0.1 */
        scope_add(se, sym);
    }
    /* instantiation can nest check_fn while an outer body is mid-check */
    Type *prev_ret = se->fn_ret;
    int prev_loop = se->loop_depth;
    se->loop_depth = 0;
    se->fn_ret = d->u.fn.ret;
    check_block(se, d->u.fn.body);
    if (d->u.fn.ret->kind != TY_VOID
        && !block_terminates(d->u.fn.body))
        fatal_at(E0703, d->span,
                 "function '%s' does not return a value on all paths",
                 d->u.fn.name);
    se->fn_ret = prev_ret;
    se->loop_depth = prev_loop;
    pop_scope(se);
}

static void check_test(Sema *se, Decl *d)
{
    push_scope(se);
    Type *prev_ret = se->fn_ret;
    int prev_loop = se->loop_depth;
    se->loop_depth = 0;
    se->fn_ret = type_prim(TY_VOID);
    check_block(se, d->u.test.body);
    se->fn_ret = prev_ret;
    se->loop_depth = prev_loop;
    pop_scope(se);
}

/* plain-name call sites inside a module resolve to its mangled fns */
static void push_module_scope(Sema *se, const char *modname)
{
    if (!modname) {
        push_scope(se);
        return;
    }
    Scope *saved = se->scope;
    while (se->scope->parent)
        se->scope = se->scope->parent;
    push_scope(se);
    for (size_t i = 0; i < se->prog->decls.len; i++) {
        Decl *d = se->prog->decls.items[i];
        if (d->kind != DL_FN || !d->modname || d->modname != modname
            || d->u.fn.recv)
            continue;
        Sym *real = scope_find(se->scope, d->regname);
        if (!real)
            continue;
        Sym alias = *real;
        alias.name = d->u.fn.name;
        alias.alias_to = d->regname;
        scope_add(se, alias);
    }
    for (size_t i = 0; i < se->modtypes.len; i++) {
        Sym *t = &se->modtypes.items[i];
        if (t->modname != modname)
            continue;
        scope_add(se, *t);
    }
    se->scope->parent = saved;
}

void sema_check(Program *prog, int allow_missing_main)
{
    Sema *se = zalloc(sizeof(Sema));
    se->prog = prog;
    push_scope(se); /* global scope */
    install_builtin_string(prog);
    for (size_t i = 0; i < prog->decls.len; i++) {
        se->curmod = prog->decls.items[i]->modname;
        register_decl(se, prog->decls.items[i]);
    }
    se->curmod = NULL;
    check_all_type_cycles(se);
    /* freestanding kernels may use kmain or no entry at all */
    if (!se->has_main && !allow_missing_main && !prog->freestanding)
        diag_fatal_global(E0411, "no 'fn main' found in program");
    /* is_move fixpoint: a struct is linear if it is a resource or has a
     * linear field; iterate until the mark stops propagating */
    for (int changed = 1; changed;) {
        changed = 0;
        for (size_t i = 0; i < prog->decls.len; i++) {
            Decl *d = prog->decls.items[i];
            if (d->kind != DL_TYPE || d->u.type.alias_ty
                || d->u.type.tparams.len > 0)
                continue;
            for (size_t j = 0; j < d->u.type.fields.len; j++) {
                Type *ft = d->u.type.fields.items[j].ty;
                if (ft->kind == TY_MUTREF
                    || (ft->kind == TY_STRUCT && ft->is_move)) {
                    Type *st = type_struct(d->u.type.name);
                    if (!st->is_move) {
                        st->is_move = 1;
                        changed = 1;
                    }
                }
            }
        }
    }
    const char *curmod = NULL;
    bool have_curmod = false;
    for (size_t i = 0; i < prog->decls.len; i++) {
        Decl *d = prog->decls.items[i];
        if (prog->freestanding && d->kind == DL_FN
            && (hosted_only_module(d->modname)
                || decl_is_hosted_only(d)))
            continue;
        if ((d->kind == DL_FN && d->u.fn.tparams.len == 0)
            || d->kind == DL_TEST) {
            if (!have_curmod || d->modname != curmod) {
                if (have_curmod)
                    pop_scope(se);
                curmod = d->modname;
                push_module_scope(se, curmod);
                have_curmod = true;
            }
            se->curmod = d->modname;
            if (d->kind == DL_FN)
                check_fn(se, d);
            else
                check_test(se, d);
        }
    }
    if (have_curmod)
        pop_scope(se);
}
