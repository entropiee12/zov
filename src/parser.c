/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 entropiee and contributors
 */

#include "parser.h"
#include "diag.h"

typedef struct Parser {
    Lexer lx;
    Token prev;
    const char *source;
    FILE *view;
    int view_version;
    size_t depth;
    int bounded;
    size_t tokens;
} Parser;

static Token *tok(Parser *p)
{
    return &p->lx.tok;
}

static TokenKind kind(Parser *p)
{
    return p->lx.tok.kind;
}

static size_t offset(Parser *p, const char *at)
{
    return (size_t)(at - p->source);
}

static int horizontal_space(char c)
{
    return c == ' ' || c == '\t' || c == '\f' || c == '\v';
}

static int line_doc_comment(const char *source, size_t line_end,
                            size_t *comment_start, size_t *comment_end)
{
    size_t end = line_end;
    if (end > 0 && source[end - 1] == '\r')
        --end;
    size_t start = end;
    while (start > 0 && source[start - 1] != '\n')
        --start;
    size_t marker = start;
    while (marker < end && horizontal_space(source[marker]))
        ++marker;
    if (end - marker < 3 || memcmp(source + marker, "///", 3) != 0)
        return 0;
    *comment_start = marker;
    *comment_end = end;
    return 1;
}

/* Documentation comments are a lexical convention over ordinary line
 * comments. Only contiguous `///` lines directly above the declaration are
 * attached; a blank line or an ordinary comment ends the group. */
static int documentation_span(const char *source, size_t decl_start,
                               size_t *doc_start, size_t *doc_end)
{
    size_t cursor = decl_start;
    while (cursor > 0 && horizontal_space(source[cursor - 1]))
        --cursor;
    if (cursor > 0 && source[cursor - 1] == '\r')
        --cursor;
    if (cursor == 0 || source[cursor - 1] != '\n')
        return 0;
    --cursor;
    if (cursor > 0 && source[cursor - 1] == '\r')
        --cursor;

    size_t start, end;
    if (!line_doc_comment(source, cursor, &start, &end))
        return 0;
    size_t last_end = end;
    size_t first_start = start;
    cursor = start;
    while (cursor > 0 && source[cursor - 1] != '\n')
        --cursor;
    while (cursor > 0) {
        size_t line_end = cursor - 1; /* newline before this documentation line */
        if (line_end > 0 && source[line_end - 1] == '\r')
            --line_end;
        if (!line_doc_comment(source, line_end, &start, &end))
            break;
        first_start = start;
        cursor = start;
        while (cursor > 0 && source[cursor - 1] != '\n')
            --cursor;
    }
    *doc_start = first_start;
    *doc_end = last_end;
    return 1;
}

static void emit_decl_view(Parser *p, const Decl *decl)
{
    if (!p->view || p->view_version < 2)
        return;

    const char *kind = "unknown";
    const char *name = "";
    switch (decl->kind) {
    case DL_USE:
        kind = "use";
        name = decl->u.use.path ? decl->u.use.path : "";
        break;
    case DL_TYPE:
        kind = "type";
        name = decl->u.type.name ? decl->u.type.name : "";
        break;
    case DL_FN:
        kind = "fn";
        name = decl->u.fn.sname && decl->u.fn.mname
            ? decl->u.fn.mname
            : (decl->u.fn.name ? decl->u.fn.name : "");
        break;
    case DL_TEST:
        kind = "test";
        name = decl->u.test.desc ? decl->u.test.desc : "";
        break;
    }

    fprintf(p->view, "D %s %d %zu %zu ", kind, decl->exported,
            offset(p, decl->span.start), offset(p, p->prev.end));
    for (const unsigned char *s = (const unsigned char *)name; *s; ++s)
        fprintf(p->view, "%02x", (unsigned)*s);
    fputc('\n', p->view);

    if (p->view_version < 4
        || (decl->kind != DL_TYPE && decl->kind != DL_FN))
        return;
    const char *surface_end = decl->api_end ? decl->api_end : p->prev.end;
    size_t doc_start = 0, doc_end = 0;
    int has_doc = documentation_span(p->source,
                                     offset(p, decl->span.start),
                                     &doc_start, &doc_end);
    fprintf(p->view, "A %s %d %zu %zu %zu %zu %d %zu %zu ", kind,
            decl->exported, offset(p, decl->span.start),
            offset(p, p->prev.end), offset(p, decl->span.start),
            offset(p, surface_end), has_doc,
            has_doc ? doc_start : 0, has_doc ? doc_end : 0);
    for (const unsigned char *s = (const unsigned char *)name; *s; ++s)
        fprintf(p->view, "%02x", (unsigned)*s);
    fputc('\n', p->view);
}

static void enter_view(Parser *p)
{
    if (p->bounded && ++p->depth > 128)
        fatal_at("LIMIT", tok(p)->span, "Parser nesting limit exceeded (128 levels).");
}

static void leave_view(Parser *p)
{
    if (p->bounded)
        --p->depth;
}

static void advance(Parser *p)
{
    if (p->view && tok(p)->start && kind(p) != TK_EOF) {
        if (++p->tokens > 250000)
            fatal_at("LIMIT", tok(p)->span, "Token limit exceeded (250000 tokens).");
        fprintf(p->view, "T %zu %zu\n", offset(p, tok(p)->start), offset(p, tok(p)->end));
    }
    p->prev = p->lx.tok;
    lex_next(&p->lx);
}

static void emit_view_error(FILE *view, const char *source, size_t source_len,
                            const Diagnostic *error)
{
    size_t start = source_len;
    uintptr_t at = (uintptr_t)error->primary.src_ptr;
    uintptr_t beginning = (uintptr_t)source;
    if (at >= beginning && at - beginning <= source_len)
        start = (size_t)(at - beginning);
    size_t remaining = source_len - start;
    size_t width = error->primary.len > 0
        ? (size_t)error->primary.len : 0;
    if (width > remaining)
        width = remaining;
    const char *code = error->code ? error->code : "LIMIT";
    const char *message = error->message
        ? error->message : "Syntax parsing failed.";
    fprintf(view, "E %zu %zu %s ", start, start + width, code);
    for (const unsigned char *p = (const unsigned char *)message; *p; ++p)
        fprintf(view, "%02x", (unsigned)*p);
    fputc('\n', view);
}

static int is_decl_start(TokenKind token)
{
    return token == TK_USE || token == TK_TYPE || token == TK_FN
           || token == TK_TEST || token == TK_EXPORT;
}

static int token_starts_line(Parser *p)
{
    const char *line = tok(p)->start;
    if (!line)
        return 0;
    while (line > p->source && line[-1] != '\n')
        --line;
    for (const char *at = line; at < tok(p)->start; ++at)
        if (*at != ' ' && *at != '\t' && *at != '\r')
            return 0;
    return 1;
}

/* After a malformed declaration, stop before a later declaration keyword at
   the start of a source line. This also recovers from an unclosed block; a
   nested declaration is not valid Zov syntax, so treating one as a new
   top-level candidate only produces another useful diagnostic. */
static int recover_to_decl(Parser *p, const char *failed_start,
                           size_t source_len, size_t *error_count)
{
    for (;;) {
        Token *current = tok(p);
        if (current->kind == TK_EOF)
            return 0;
        if (current->start > failed_start && is_decl_start(current->kind)
            && token_starts_line(p))
            return 1;

        DiagTrap *trap = calloc(1, sizeof(*trap));
        if (!trap) {
            Diagnostic error = {0};
            error.code = "LIMIT";
            error.message = "Out of memory while recovering syntax view";
            emit_view_error(p->view, p->source, source_len, &error);
            ++*error_count;
            return 0;
        }
        diag_trap_push(trap);
        if (setjmp(trap->env) != 0) {
            Diagnostic error = trap->diagnostic;
            char code[32];
            char message[sizeof(trap->message)];
            snprintf(code, sizeof(code), "%s",
                     error.code ? error.code : "LIMIT");
            snprintf(message, sizeof(message), "%s",
                     error.message ? error.message : "Syntax parsing failed.");
            error.code = code;
            error.message = message;
            diag_trap_pop(trap);
            free(trap);
            emit_view_error(p->view, p->source, source_len, &error);
            ++*error_count;
            return 0;
        }
        advance(p);
        diag_trap_pop(trap);
        free(trap);
    }
}

static void expect(Parser *p, TokenKind k, const char *what)
{
    if (kind(p) != k)
        fatal_at(E0201, tok(p)->span, "expected %s", what);
    advance(p);
}

/* A missing ';' at the end of a line is reported at the previous
 * token's end.  Pointing at the first token of the next line is
 * misleading: that token usually begins the following statement and is
 * not what the user forgot.  Same-line errors still point at the stray
 * token, which is more useful there. */
static void expect_semi(Parser *p, const char *what)
{
    if (kind(p) == TK_SEMI) {
        advance(p);
        return;
    }
    Token prev = p->prev;
    Span cur = tok(p)->span;
    if (prev.end && prev.span.line < cur.line) {
        Span at = prev.span;
        at.start = prev.end;
        at.end = prev.end;
        at.col = prev.span.col + (size_t)(prev.end - prev.start);
        fatal_at(E0201, at, "expected %s", what);
    }
    fatal_at(E0201, cur, "expected %s", what);
}

static const char *tok_desc(Parser *p)
{
    static char buf[64];
    switch (kind(p)) {
    case TK_EOF: return "end of file";
    case TK_IDENT: snprintf(buf, sizeof(buf), "identifier '%s'", tok(p)->name);
        return buf;
    default: snprintf(buf, sizeof(buf), "'%.*s'",
                      (int)(tok(p)->end - tok(p)->start), tok(p)->start);
        return buf;
    }
}

static void eat_semi(Parser *p)
{
    if (kind(p) == TK_SEMI)
        advance(p);
}

static int at(Parser *p, TokenKind k)
{
    return kind(p) == k;
}

/* raw-source lookahead: is '::' the next non-space text? (pattern only) */
static int at_next_coloncolon(Parser *p)
{
    const char *q = tok(p)->end;
    while (*q == ' ' || *q == '\t' || *q == '\n' || *q == '\r')
        q++;
    return q[0] == ':' && q[1] == ':';
}

/* ---- types ---- */

static Type *parse_type(Parser *p);

static int at_type_start(Parser *p)
{
    switch (kind(p)) {
    case TK_VOID: case TK_I8: case TK_I16: case TK_I32: case TK_I64:
    case TK_ISIZE: case TK_U8: case TK_U16: case TK_U32: case TK_U64:
    case TK_USIZE: case TK_F32: case TK_F64: case TK_BOOL:
    case TK_CHAR_KW: case TK_STR_KW: case TK_NULLABLE:
    case TK_STAR: case TK_AMP: case TK_LBRACKET: case TK_IDENT:
    case TK_BANG: case TK_LPAREN:
        return 1;
    default:
        return 0;
    }
}

static Type *parse_primitive(Parser *p)
{
    static const struct { TokenKind tk; TypeKind ty; } tab[] = {
        {TK_VOID, TY_VOID}, {TK_I8, TY_I8}, {TK_I16, TY_I16},
        {TK_I32, TY_I32}, {TK_I64, TY_I64}, {TK_ISIZE, TY_ISIZE},
        {TK_U8, TY_U8}, {TK_U16, TY_U16}, {TK_U32, TY_U32},
        {TK_U64, TY_U64}, {TK_USIZE, TY_USIZE},
        {TK_F32, TY_F32}, {TK_F64, TY_F64},
        {TK_BOOL, TY_BOOL}, {TK_CHAR_KW, TY_CHAR}, {TK_STR_KW, TY_STR},
    };
    for (size_t i = 0; i < sizeof(tab) / sizeof(tab[0]); i++)
        if (tab[i].tk == kind(p)) {
            advance(p);
            return type_prim(tab[i].ty);
        }
    fatal_at(E0203, tok(p)->span, "expected type");
    return NULL;
}

static Type *parse_type_inner(Parser *p);

static Type *parse_type(Parser *p)
{
    enter_view(p);
    Type *node = parse_type_inner(p);
    leave_view(p);
    return node;
}

static Type *parse_type_inner(Parser *p)
{
    switch (kind(p)) {
    case TK_BANG: {
        // '!T' error type; named at the type declaration site by sema
        advance(p);
        return type_err(NULL, parse_type(p));
    }
    case TK_LPAREN: {
        advance(p);
        Type *first = parse_type(p);
        if (!at(p, TK_PIPE)) {
            expect(p, TK_RPAREN, "')'");
            return first;
        }
        TypeList members = {0};        da_push(&members, first);
        while (at(p, TK_PIPE)) {
            advance(p);
            da_push(&members, parse_type(p));
        }
        expect(p, TK_RPAREN, "')'");
        return type_union(&members);
    }
    case TK_NULLABLE:
        advance(p);
        expect(p, TK_STAR, "'*' after 'nullable'");
        return type_ptr(parse_type(p), 1);
    case TK_STAR:
        advance(p);
        return type_ptr(parse_type(p), 0);
    case TK_AMP:
        advance(p);
        if (at(p, TK_MUT)) {
            advance(p);
            return type_ref(parse_type(p), 1);
        }
        return type_ref(parse_type(p), 0);
    case TK_LBRACKET: {
        /* LL(1) split: '[]' slice vs '[N]' fixed array */
        advance(p);
        if (at(p, TK_RBRACKET)) {
            advance(p);
            return type_slice(parse_type(p));
        }
        if (!at(p, TK_INT))
            fatal_at(E0201, tok(p)->span, "expected array length");
        size_t n = (size_t)tok(p)->int_val;
        advance(p);
        expect(p, TK_RBRACKET, "']'");
        return type_array(parse_type(p), n);
    }
    default:
        if (at(p, TK_IDENT)) {
            const char *name = tok(p)->name;
            Span sp = tok(p)->span;
            advance(p);
            if (at(p, TK_COLONCOLON)) {
                // qualified C type: ns::Name resolves in sema via cimport
                advance(p);
                if (!at(p, TK_IDENT))
                    fatal_at(E0208, tok(p)->span, "expected type name after '::'");
                char joined[256];
                snprintf(joined, sizeof(joined), "%s::%s", name,
                         tok(p)->name);
                advance(p);
                if (at(p, TK_LBRACKET)) {
                    /* vec::Vec[i32]: qualified generic instantiation */
                    Type *inst = zalloc(sizeof(Type));
                    inst->kind = TY_INST;
                    inst->name = str_intern_c(joined);
                    advance(p);
                    for (;;) {
                        da_push(&inst->members, parse_type(p));
                        if (at(p, TK_COMMA)) {
                            advance(p);
                            continue;
                        }
                        break;
                    }
                    expect(p, TK_RBRACKET, "']'");
                    return inst;
                }
                return type_struct(str_intern_c(joined));
            }
            if (at(p, TK_LBRACKET)) {
                /* Name[T, U]: instantiation; resolved by sema */
                Type *inst = zalloc(sizeof(Type));
                inst->kind = TY_INST;
                inst->name = name;
                advance(p);
                for (;;) {
                    da_push(&inst->members, parse_type(p));
                    if (at(p, TK_COMMA)) {
                        advance(p);
                        continue;
                    }
                    break;
                }
                expect(p, TK_RBRACKET, "']'");
                return inst;
            }
            (void)sp;
            return type_struct(name);
        }
        return parse_primitive(p);
    }
}

/* ---- expressions ---- */

static Expr *parse_expr(Parser *p);
static Expr *parse_binary(Parser *p, int min_prec);

static Expr *parse_interpolation_hole(Parser *outer, Parser *inner)
{
    if (!outer->bounded) {
        lex_next(&inner->lx);
        return parse_expr(inner);
    }
    inner->bounded = 1;
    inner->depth = outer->depth;
    /* setjmp storage needs the implementation's full jmp_buf alignment;
       the AST arena only promises eight-byte alignment. */
    DiagTrap *trap = calloc(1, sizeof(*trap));
    if (!trap)
        fatal_at("LIMIT", tok(outer)->span,
                 "Out of memory while parsing string interpolation");
    diag_trap_push(trap);
    if (setjmp(trap->env) != 0) {
        const char *code = trap->diagnostic.code;
        char message[sizeof(trap->message)];
        snprintf(message, sizeof(message), "%s", trap->message);
        diag_trap_pop(trap);
        free(trap);
        fatal_at(code, tok(outer)->span, "%s", message);
        return NULL;
    }
    lex_next(&inner->lx);
    Expr *hole = parse_expr(inner);
    diag_trap_pop(trap);
    free(trap);
    return hole;
}

// "a{x}b" desugars to "a" + (x) + "b"; '\{' stays literal via marker 0x01
static Expr *build_string_expr(Parser *p, const char *val, size_t len)
{
    Expr *chain = NULL;
    size_t i = 0;
    while (i < len) {
        size_t start = i;
        while (i < len && val[i] != '{')
            i++;
        if (i > start) {
            Expr *seg = expr_new(EX_STR, p->lx.tok.span);
            seg->u.slit.v = val + start;
            seg->u.slit.len = i - start;
            if (chain) {
                Expr *add = expr_new(EX_BINARY, chain->span);
                add->u.binary.op = TK_PLUS;
                add->u.binary.lhs = chain;
                add->u.binary.rhs = seg;
                chain = add;
            } else {
                chain = seg;
            }
        }
        if (i >= len)
            break;
        /* interpolation hole: reparse the inner source as an expression */
        size_t inner_start = ++i;
        while (i < len && val[i] != '}')
            i++;
        if (i >= len)
            fatal_at(E0204, p->lx.tok.span, "unterminated '{' interpolation");
        char *src = zalloc(i - inner_start + 1);
        memcpy(src, val + inner_start, i - inner_start);
        src[i - inner_start] = '\0';
        Parser *sub = zalloc(sizeof(Parser));
        lex_init(&sub->lx, src, p->lx.tok.span.file);
        Expr *hole = parse_interpolation_hole(p, sub);
        if (sub->lx.tok.kind != TK_EOF)
            fatal_at(E0204, p->bounded ? tok(p)->span : sub->lx.tok.span,
                     "unexpected token in interpolation");
        if (!chain) {
            chain = hole;
            i++;
            continue;
        }
        Expr *add = expr_new(EX_BINARY, chain->span);
        add->u.binary.op = TK_PLUS;
        add->u.binary.lhs = chain;
        add->u.binary.rhs = hole;
        chain = add;
        i++;
    }
    if (!chain) {
        Expr *seg = expr_new(EX_STR, p->lx.tok.span);
        seg->u.slit.v = val;
        seg->u.slit.len = 0;
        return seg;
    }
    return chain;
}
static Block *parse_block(Parser *p);
static Stmt *parse_stmt(Parser *p);
static Stmt *parse_arm_jump(Parser *p, Span sp)
{
    if (at(p, TK_RETURN)) {
        advance(p);
        Stmt *s = stmt_new(ST_RETURN, sp);
        if (!at(p, TK_COMMA) && !at(p, TK_RBRACE))
            s->u.ret = parse_expr(p);
        return s;
    }
    if (at(p, TK_BREAK)) {
        advance(p);
        return stmt_new(ST_BREAK, sp);
    }
    advance(p);
    return stmt_new(ST_CONTINUE, sp);
}

static Expr *parse_match(Parser *p)
{
    Span sp = tok(p)->span;
    advance(p); /* 'match' */
    if (!at(p, TK_LPAREN))
        diag_fatal_at(E0201, tok(p)->span, NULL, NULL, NULL,
                      "write match (expr) { ... }",
                      "expected '(' after 'match', found %s", tok_desc(p));
    advance(p);
    Expr *e = expr_new(EX_MATCH, sp);
    e->u.match.scrutinee = parse_expr(p);
    expect(p, TK_RPAREN, "')' after match scrutinee");
    expect(p, TK_LBRACE, "'{' in match");
    while (!at(p, TK_RBRACE) && !at(p, TK_EOF)) {
        if (!at(p, TK_CASE))
            diag_fatal_at(E0201, tok(p)->span, NULL, NULL, NULL,
                          "each arm starts with 'case': case pattern => value",
                          "expected 'case' at the start of a match arm, "
                          "found %s", tok_desc(p));
        advance(p);
        MatchArm arm;
        memset(&arm, 0, sizeof(arm));
        arm.span = tok(p)->span;
        if (at(p, TK_NULL)) {
            arm.kind = PAT_NULL;
            advance(p);
        } else if (at(p, TK_IDENT) && zstr_eq(tok(p)->name, "_")) {
            arm.kind = PAT_WILDCARD;
            advance(p);
        } else if (at(p, TK_INT) || at(p, TK_FLOAT) || at(p, TK_CHAR)
                   || at(p, TK_STR) || at(p, TK_TRUE) || at(p, TK_FALSE)) {
            arm.kind = PAT_LIT;
            arm.pat = expr_new(EX_INT, tok(p)->span);
            if (at(p, TK_INT)) {
                arm.pat->kind = EX_INT;
                arm.pat->u.ilit.v = tok(p)->int_val;
                arm.pat->u.ilit.suffix = tok(p)->suffix;
            } else if (at(p, TK_CHAR)) {
                arm.pat->kind = EX_CHAR;
                arm.pat->u.clit.v = tok(p)->char_val;
            } else if (at(p, TK_STR)) {
                /* patterns take raw literals: no interpolation */
                arm.pat->kind = EX_STR;
                arm.pat->u.slit.v = tok(p)->str_val;
                arm.pat->u.slit.len = tok(p)->str_len;
            } else {
                arm.pat->kind = EX_BOOL;
                arm.pat->u.blit.v = (kind(p) == TK_TRUE);
            }
            advance(p);
        } else if (at(p, TK_IDENT) && at_next_coloncolon(p)) {
            /* qualified enum variant: Color::Red */
            arm.kind = PAT_TYPE_VAL;
            char joined[256];
            snprintf(joined, sizeof(joined), "%s", tok(p)->name);
            advance(p);
            advance(p);
            if (!at(p, TK_IDENT))
                fatal_at(E0208, tok(p)->span, "expected variant name after '::'");
            snprintf(joined + strlen(joined), sizeof(joined) - strlen(joined),
                     "::%s", tok(p)->name);
            arm.name = str_intern_c(joined);
            advance(p);
        } else if (at(p, TK_LET)) {
            arm.kind = PAT_TYPE_BIND;
            advance(p);
            if (!at(p, TK_IDENT))
                fatal_at(E0205, tok(p)->span, "expected binder name in case let");
            arm.name = tok(p)->name;
            advance(p);
            expect(p, TK_COLON, "':' in case let pattern");
            arm.ty = parse_type(p);
        } else if (at(p, TK_IDENT)) {
            arm.kind = PAT_TYPE_VAL;
            arm.name = tok(p)->name;
            advance(p);
        } else {
            fatal_at(E0205, tok(p)->span, "expected match pattern");
        }
        expect(p, TK_FATARROW, "'=>' in match arm");
        if (at(p, TK_RETURN) || at(p, TK_BREAK) || at(p, TK_CONTINUE)) {
            arm.jump = parse_arm_jump(p, tok(p)->span);
        } else if (at(p, TK_LBRACE)) {
            // block-bodied arm: legal in statement matches only
            arm.jump = stmt_new(ST_BLOCK, tok(p)->span);
            arm.jump->u.block = parse_block(p);
        } else {
            arm.val = parse_expr(p);
        }
        da_push(&e->u.match.arms, arm);
        if (at(p, TK_COMMA)) {
            advance(p);
            continue;
        }
        if (!at(p, TK_RBRACE) && !at(p, TK_EOF))
            diag_fatal_at(E0201, tok(p)->span, NULL, NULL, NULL,
                          "separate match arms with ','",
                          "expected ',' between match arms, found %s",
                          tok_desc(p));
        break;
    }
    expect(p, TK_RBRACE, "'}' after match arms");
    return e;
}

static Expr *parse_primary(Parser *p)
{
    Span sp = tok(p)->span;
    switch (kind(p)) {
    case TK_MATCH:
        return parse_match(p);
    case TK_INT: {
        Expr *e = expr_new(EX_INT, sp);
        e->u.ilit.v = tok(p)->int_val;
        e->u.ilit.suffix = tok(p)->suffix;
        advance(p);
        return e;
    }
    case TK_FLOAT: {
        Expr *e = expr_new(EX_FLOAT, sp);
        e->u.flit.v = tok(p)->float_val;
        e->u.flit.suffix = tok(p)->suffix;
        advance(p);
        return e;
    }
    case TK_STR: {
        Expr *e = build_string_expr(p, tok(p)->str_val, tok(p)->str_len);
        advance(p);
        return e;
    }
    case TK_CHAR: {
        Expr *e = expr_new(EX_CHAR, sp);
        e->u.clit.v = tok(p)->char_val;
        advance(p);
        return e;
    }
    case TK_TRUE:
    case TK_FALSE: {
        Expr *e = expr_new(EX_BOOL, sp);
        e->u.blit.v = (kind(p) == TK_TRUE);
        advance(p);
        return e;
    }
    case TK_NULL: {
        advance(p);
        return expr_new(EX_NULL, sp);
    }
    case TK_IDENT: {
        Expr *e = expr_new(EX_IDENT, sp);
        e->u.ident = tok(p)->name;
        advance(p);
        return e;
    }
    case TK_LPAREN: {
        advance(p);
        Expr *e = parse_expr(p);
        expect(p, TK_RPAREN, "')'");
        return e;
    }
    case TK_LBRACKET: {
        /* fixed-array literal: [e0, e1, ...] (slices are postfix ops) */
        advance(p);
        Expr *e = expr_new(EX_ARR_LIT, sp);
        if (!at(p, TK_RBRACKET)) {
            for (;;) {
                da_push(&e->u.elems, parse_expr(p));
                if (at(p, TK_COMMA)) {
                    advance(p);
                    if (at(p, TK_RBRACKET))
                        break; /* trailing comma */
                    continue;
                }
                break;
            }
        }
        expect(p, TK_RBRACKET, "']' after array literal");
        return e;
    }
    default:
        fatal_at(E0202, sp, "expected expression, found %s", tok_desc(p));
        return NULL;
    }
}

static Expr *parse_call_args(Parser *p, Expr *callee)
{
    Expr *e = expr_new(EX_CALL, callee->span);
    e->u.call.callee = callee;
    advance(p); /* '(' */
    if (!at(p, TK_RPAREN)) {
        for (;;) {
            da_push(&e->u.call.args, parse_expr(p));
            if (at(p, TK_COMMA)) {
                advance(p);
                if (at(p, TK_RPAREN))
                    break;
                continue;
            }
            break;
        }
    }
    expect(p, TK_RPAREN, "')' or ','");
    e->span.end = tok(p)->start;
    return e;
}

static Expr *parse_binary_after(Parser *p, Expr *lhs, int min_prec);
static Expr *parse_postfix_after(Parser *p, Expr *e);
static Expr *parse_slice_rest(Parser *p, Expr *base, Expr *start);

/* '[' after an expression: generic args vs indexing. A bare-ident arg
 * is ambiguous (Foo[T] vs arr[i]); the token AFTER ']' disambiguates. */
static Expr *parse_postfix_bracket(Parser *p, Expr *base)
{
    Span sp = tok(p)->span;
    advance(p); /* '[' */
    if (at(p, TK_IDENT)
        && (base->kind == EX_IDENT || base->kind == EX_NS_IDENT)) {
        const char *nm = tok(p)->name;
        Span nsp = tok(p)->span;
        advance(p);
        if (at(p, TK_RBRACKET)) {
            advance(p);
            if (at(p, TK_LBRACE) || at(p, TK_LPAREN)) {
                Expr *g = expr_new(EX_GENERIC, sp);
                g->u.generic.base = base;
                da_push(&g->u.generic.targs, type_struct(nm));
                return g;
            }
            /* plain index by identifier: arr[i] */
            Expr *idx = expr_new(EX_IDENT, nsp);
            idx->u.ident = nm;
            Expr *e = expr_new(EX_INDEX, sp);
            e->u.index.base = base;
            e->u.index.index = idx;
            return e;
        }
        if (at(p, TK_COMMA)) {
            /* multi-arg generic: Name[K, V] in expr position */
            Expr *g = expr_new(EX_GENERIC, sp);
            g->u.generic.base = base;
            da_push(&g->u.generic.targs, type_struct(nm));
            while (at(p, TK_COMMA)) {
                advance(p);
                /* full type syntax: primitives, pointers, and nested
                 * generic instantiations are valid type arguments */
                da_push(&g->u.generic.targs, parse_type(p));
            }
            expect(p, TK_RBRACKET, "']'");
            return g;
        }
        /* not a lone ident: general index or slice expression */
        Expr *idx0 = expr_new(EX_IDENT, nsp);
        idx0->u.ident = nm;
        Expr *idx = parse_binary_after(p, parse_postfix_after(p, idx0), 1);
        if (at(p, TK_DOTDOT)) {
            advance(p);
            return parse_slice_rest(p, base, idx);
        }
        expect(p, TK_RBRACKET, "']'");
        Expr *e = expr_new(EX_INDEX, sp);
        e->u.index.base = base;
        e->u.index.index = idx;
        return e;
    }
    switch (kind(p)) {
    case TK_VOID: case TK_I8: case TK_I16: case TK_I32: case TK_I64:
    case TK_ISIZE: case TK_U8: case TK_U16: case TK_U32: case TK_U64:
    case TK_USIZE: case TK_F32: case TK_F64: case TK_BOOL:
    case TK_CHAR_KW: case TK_STR_KW: case TK_NULLABLE:
    case TK_STAR: case TK_AMP: case TK_LBRACKET: {
        Expr *e = expr_new(EX_GENERIC, sp);
        e->u.generic.base = base;
        for (;;) {
            da_push(&e->u.generic.targs, parse_type(p));
            if (at(p, TK_COMMA)) {
                advance(p);
                continue;
            }
            break;
        }
        expect(p, TK_RBRACKET, "']'");
        return e;
    }
    default: {
        if (at(p, TK_DOTDOT)) {
            advance(p);
            return parse_slice_rest(p, base, NULL);
        }
        Expr *idx = parse_expr(p);
        if (at(p, TK_DOTDOT)) {
            advance(p);
            return parse_slice_rest(p, base, idx);
        }
        expect(p, TK_RBRACKET, "']'");
        Expr *e = expr_new(EX_INDEX, sp);
        e->u.index.base = base;
        e->u.index.index = idx;
        return e;
    }
    }
}

/* x[a..b], x[a..], x[..b]: shared tail after the '..' is seen */
static Expr *parse_slice_rest(Parser *p, Expr *base, Expr *start)
{
    Expr *e = expr_new(EX_SLICE, base->span);
    e->u.slice.base = base;
    e->u.slice.start = start;
    if (!at(p, TK_RBRACKET)) {
        e->u.slice.end = parse_expr(p);
    }
    expect(p, TK_RBRACKET, "']'");
    return e;
}

/* Name{ f = e, ... } / Name[T]{ ... }: struct literal. */
static Expr *parse_struct_lit(Parser *p, Expr *base)
{
    Expr *e = expr_new(EX_STRUCT_LIT, base->span);
    if (base->kind == EX_GENERIC) {
        Expr *gb = base->u.generic.base;
        if (gb->kind != EX_IDENT)
            fatal_at(E0206, base->span, "struct literal name must be an identifier");
        e->u.stlit.name = gb->u.ident;
        e->u.stlit.targs.items = base->u.generic.targs.items;
        e->u.stlit.targs.len = base->u.generic.targs.len;
        e->u.stlit.targs.cap = base->u.generic.targs.cap;
    } else if (base->kind == EX_IDENT) {
        e->u.stlit.name = base->u.ident;
    } else {
        fatal_at(E0206, base->span, "invalid struct literal");
    }
    expect(p, TK_LBRACE, "'{' in struct literal");
    while (!at(p, TK_RBRACE)) {
        if (at(p, TK_DOTDOT)) {
            /* trailing .. : remaining fields zero-initialize */
            advance(p);
            break;
        }
        if (at(p, TK_DOT))
            advance(p); /* accept .field = e and field = e */
        if (!at(p, TK_IDENT))
            fatal_at(E0206, tok(p)->span, "expected field name in struct literal");
        FieldInit fi;
        memset(&fi, 0, sizeof(fi));
        fi.name = tok(p)->name;
        fi.span = tok(p)->span;
        advance(p);
        expect(p, TK_ASSIGN, "'=' in struct literal field");
        fi.val = parse_expr(p);
        da_push(&e->u.stlit.fields, fi);
        if (at(p, TK_COMMA)) {
            advance(p);
            continue;
        }
        break;
    }
    expect(p, TK_RBRACE, "'}' after struct literal");
    return e;
}

static Expr *parse_postfix_after(Parser *p, Expr *e)
{
    for (;;) {
        switch (kind(p)) {
        case TK_LPAREN:
            e = parse_call_args(p, e);
            break;
        case TK_LBRACKET:
            e = parse_postfix_bracket(p, e);
            break;
        case TK_LBRACE:
            e = parse_struct_lit(p, e);
            break;
        case TK_DOT:
            advance(p);
            if (!at(p, TK_IDENT))
                fatal_at(E0208, tok(p)->span, "expected field name after '.'");
            {
                Expr *f = expr_new(EX_FIELD, e->span);
                f->u.field.base = e;
                f->u.field.name = tok(p)->name;
                advance(p);
                e = f;
            }
            break;
        case TK_COLONCOLON: {
            advance(p);
            if (!at(p, TK_IDENT))
                fatal_at(E0208, tok(p)->span, "expected symbol after '::'");
            if (e->kind == EX_NS_IDENT) {
                /* std::io::println: fold deeper segments into the qualifier */
                char joined[256];
                snprintf(joined, sizeof(joined), "%s::%s",
                         e->u.nident.ns, e->u.nident.name);
                e->u.nident.ns = str_intern_c(joined);
                e->u.nident.name = tok(p)->name;
                advance(p);
                break;
            }
            if (e->kind != EX_IDENT)
                fatal_at(E0208, e->span, "namespace qualifier must be an identifier");
            Expr *ns = expr_new(EX_NS_IDENT, e->span);
            ns->u.nident.ns = e->u.ident;
            ns->u.nident.name = tok(p)->name;
            advance(p);
            e = ns;
            break;
        }
        case TK_AS: {
            advance(p);
            Expr *c = expr_new(EX_CAST, e->span);
            c->u.cast.e = e;
            c->u.cast.t = parse_type(p);
            e = c;
            break;
        }
        case TK_QUESTION: {
            advance(p);
            Expr *t = expr_new(EX_TRY, e->span);
            t->u.tryy = e;
            e = t;
            break;
        }
        case TK_BANG: {
            advance(p);
            Expr *u = expr_new(EX_UNWRAP, e->span);
            u->u.unwrap = e;
            e = u;
            break;
        }
        default:
            return e;
        }
    }
}

static Expr *parse_postfix(Parser *p)
{
    return parse_postfix_after(p, parse_primary(p));
}

static Expr *parse_unary_inner(Parser *p);

static Expr *parse_unary(Parser *p)
{
    enter_view(p);
    Expr *node = parse_unary_inner(p);
    leave_view(p);
    return node;
}

static Expr *parse_unary_inner(Parser *p)
{
    Span sp = tok(p)->span;
    if (at(p, TK_STAR)) {
        advance(p);
        Expr *e = expr_new(EX_DEREF, sp);
        e->u.deref = parse_unary(p);
        return e;
    }
    if (at(p, TK_MINUS) || at(p, TK_BANG) || at(p, TK_AMP)
        || at(p, TK_TILDE)) {
        TokenKind op = kind(p);
        advance(p);
        Expr *e = expr_new(EX_UNARY, sp);
        e->u.unary.op = op;
        if (op == TK_AMP && at(p, TK_MUT)) {
            advance(p);
            e->borrow_mut = 1;
        }
        e->u.unary.e = parse_unary(p);
        return e;
    }
    return parse_postfix(p);
}

// Pratt tiers mirror C: bitwise ops sit between == and relational
static int bin_prec(TokenKind k)
{
    switch (k) {
    case TK_OROR: return 1;
    case TK_ANDAND: return 2;
    case TK_PIPE: return 3;
    case TK_CARET: return 4;
    case TK_AMP: return 5;
    case TK_EQ:
    case TK_NEQ: return 6;
    case TK_LT:
    case TK_GT:
    case TK_LE:
    case TK_GE: return 7;
    case TK_SHL:
    case TK_SHR: return 8;
    case TK_PLUS:
    case TK_MINUS: return 9;
    case TK_STAR:
    case TK_SLASH:
    case TK_PERCENT: return 10;
    default: return 0;
    }
}

static Expr *parse_binary_after(Parser *p, Expr *lhs, int min_prec)
{
    for (;;) {
        int prec = bin_prec(kind(p));
        if (prec < min_prec || prec == 0)
            return lhs;
        TokenKind op = kind(p);
        advance(p);
        Expr *e = expr_new(EX_BINARY, lhs->span);
        e->u.binary.op = op;
        e->u.binary.lhs = lhs;
        e->u.binary.rhs = parse_binary(p, prec + 1);
        e->span.end = tok(p)->start; /* widen for assert diagnostics */
        lhs = e;
    }
}

static Expr *parse_binary(Parser *p, int min_prec)
{
    return parse_binary_after(p, parse_unary(p), min_prec);
}

static Expr *parse_expr_inner(Parser *p);

static Expr *parse_expr(Parser *p)
{
    enter_view(p);
    Expr *node = parse_expr_inner(p);
    leave_view(p);
    return node;
}

static Expr *parse_expr_inner(Parser *p)
{
    Expr *lhs = parse_binary(p, 1);
    if (at(p, TK_ORELSE)) {
        /* coalescing sits just above assignment in precedence */
        advance(p);
        Expr *e = expr_new(EX_ORELSE, lhs->span);
        e->u.orelse.lhs = lhs;
        if (at(p, TK_RETURN) || at(p, TK_BREAK) || at(p, TK_CONTINUE)) {
            /* diverging fallback: unrolls defers, then jumps */
            e->u.orelse.jump = parse_arm_jump(p, tok(p)->span);
        } else {
            e->u.orelse.val = parse_expr(p);
        }
        return e;
    }
    if (at(p, TK_ASSIGN)) {
        advance(p);
        Expr *e = expr_new(EX_ASSIGN, lhs->span);
        e->u.assign.lhs = lhs;
        e->u.assign.rhs = parse_expr(p);
        return e;
    }
    switch (kind(p)) {
    case TK_PLUS_EQ: case TK_MINUS_EQ: case TK_STAR_EQ: case TK_SLASH_EQ:
    case TK_PERCENT_EQ: case TK_AMP_EQ: case TK_PIPE_EQ: case TK_CARET_EQ:
    case TK_SHL_EQ: case TK_SHR_EQ: {
        /* compound forms evaluate the lvalue exactly once in C */
        Expr *e = expr_new(EX_ASSIGN, lhs->span);
        e->comp_op = kind(p);
        e->u.assign.lhs = lhs;
        advance(p);
        e->u.assign.rhs = parse_expr(p);
        return e;
    }
    default:
        return lhs;
    }
}

/* ---- statements ---- */

static Block *parse_block(Parser *p);
static Stmt *parse_stmt(Parser *p);

static Block *parse_block_inner(Parser *p);

static Block *parse_block(Parser *p)
{
    enter_view(p);
    Block *node = parse_block_inner(p);
    leave_view(p);
    return node;
}

static Block *parse_block_inner(Parser *p)
{
    const char *opening = tok(p)->start;
    expect(p, TK_LBRACE, "'{'");
    Block *b = block_new();
    while (!at(p, TK_RBRACE) && !at(p, TK_EOF)) {
        const char *start = tok(p)->start;
        const char *end = tok(p)->end;
        Stmt *stmt = parse_stmt(p);
        da_push(&b->stmts, stmt);
        if (p->view)
            fprintf(p->view, "S %zu %zu %zu %d\n", offset(p, opening),
                    offset(p, start), offset(p, end), stmt->kind == ST_RETURN);
    }
    expect(p, TK_RBRACE, "'}'");
    return b;
}

static void check_defer_target(Stmt *inner)
{
    switch (inner->kind) {
    case ST_RETURN:
    case ST_BREAK:
    case ST_CONTINUE:
        fatal_at(E0209, inner->span, "defer cannot wrap %s",
                 inner->kind == ST_RETURN ? "return"
                 : inner->kind == ST_BREAK ? "break" : "continue");
    default:
        break;
    }
}

static Stmt *parse_if_stmt_inner(Parser *p);

static Stmt *parse_if_stmt(Parser *p)
{
    enter_view(p);
    Stmt *node = parse_if_stmt_inner(p);
    leave_view(p);
    return node;
}

static Stmt *parse_if_stmt_inner(Parser *p)
{
    Span sp = tok(p)->span;
    advance(p); /* 'if' */
    expect(p, TK_LPAREN, "'(' after 'if'");
    Stmt *s = stmt_new(ST_IF, sp);
    s->u.iff.cond = parse_expr(p);
    expect(p, TK_RPAREN, "')' after condition");
    const char *then_open = tok(p)->start;
    s->u.iff.then_blk = parse_block(p);
    const char *then_close = p->prev.start;
    if (p->view)
        fprintf(p->view, "B %zu %zu %zu\n", offset(p, then_open),
                offset(p, then_close), s->u.iff.then_blk->stmts.len);
    if (at(p, TK_ELSE)) {
        const char *else_token = tok(p)->start;
        advance(p);
        if (at(p, TK_IF)) {
            s->u.iff.else_stmt = parse_if_stmt(p);
        } else {
            Stmt *eb = stmt_new(ST_BLOCK, tok(p)->span);
            eb->u.block = parse_block(p);
            s->u.iff.else_stmt = eb;
            if (p->view) {
                fprintf(p->view, "B %zu %zu %zu\n", offset(p, eb->span.start),
                        offset(p, p->prev.start), eb->u.block->stmts.len);
                fprintf(p->view, "I %zu %zu %zu %zu %zu\n",
                        offset(p, then_open), offset(p, then_close),
                        offset(p, else_token), offset(p, eb->span.start),
                        offset(p, p->prev.start));
            }
        }
    }
    eat_semi(p);
    return s;
}

static Stmt *parse_stmt_inner(Parser *p);

static Stmt *parse_stmt(Parser *p)
{
    enter_view(p);
    Stmt *node = parse_stmt_inner(p);
    leave_view(p);
    return node;
}

static Stmt *parse_stmt_inner(Parser *p)
{
    Span sp = tok(p)->span;
    switch (kind(p)) {
    case TK_LET: {
        advance(p);
        Stmt *s = stmt_new(ST_LET, sp);
        s->u.let.mut = 0;
        if (at(p, TK_MUT)) {
            s->u.let.mut = 1;
            advance(p);
        }
        if (!at(p, TK_IDENT))
            fatal_at(E0207, tok(p)->span, "expected binding name");
        s->u.let.name = tok(p)->name;
        advance(p);
        if (at(p, TK_COLON)) {
            advance(p);
            s->u.let.ty = parse_type(p);
            /* typed lets may omit '=': zero-initialized arrays/structs */
            if (at(p, TK_ASSIGN)) {
                advance(p);
                s->u.let.init = parse_expr(p);
            }
        } else {
            expect(p, TK_ASSIGN, "'=' in let binding");
            s->u.let.init = parse_expr(p);
        }
        expect_semi(p, "';' after let");
        return s;
    }
    case TK_DEFER: {
        advance(p);
        Stmt *inner = parse_stmt(p);
        check_defer_target(inner);
        Stmt *s = stmt_new(ST_DEFER, sp);
        s->u.defer = inner;
        return s;
    }
    case TK_IF:
        return parse_if_stmt(p);
    case TK_WHILE: {
        advance(p);
        expect(p, TK_LPAREN, "'(' after 'while'");
        Stmt *s = stmt_new(ST_WHILE, sp);
        s->u.whilee.cond = parse_expr(p);
        expect(p, TK_RPAREN, "')' after condition");
        const char *opening = tok(p)->start;
        s->u.whilee.body = parse_block(p);
        if (p->view)
            fprintf(p->view, "B %zu %zu %zu\n", offset(p, opening),
                    offset(p, p->prev.start), s->u.whilee.body->stmts.len);
        eat_semi(p);
        return s;
    }
    case TK_RETURN: {
        advance(p);
        Stmt *s = stmt_new(ST_RETURN, sp);
        if (!at(p, TK_SEMI))
            s->u.ret = parse_expr(p);
        expect_semi(p, "';' after return");
        return s;
    }
    case TK_BREAK:
        advance(p);
        expect_semi(p, "';' after break");
        return stmt_new(ST_BREAK, sp);
    case TK_CONTINUE:
        advance(p);
        expect_semi(p, "';' after continue");
        return stmt_new(ST_CONTINUE, sp);
    case TK_LBRACE: {
        Stmt *s = stmt_new(ST_BLOCK, sp);
        s->u.block = parse_block(p);
        eat_semi(p);
        return s;
    }
    case TK_FOR: {
        // for (let i in a..b) { ... }: half-open range, immutable index
        advance(p);
        expect(p, TK_LPAREN, "'(' after 'for'");
        expect(p, TK_LET, "'let' in range for");
        Stmt *s = stmt_new(ST_FOR_RANGE, sp);
        if (!at(p, TK_IDENT))
            fatal_at(E0207, tok(p)->span, "expected loop variable name");
        s->u.forr.name = tok(p)->name;
        advance(p);
        expect(p, TK_IN, "'in' after loop variable");
        Expr *first = parse_expr(p);
        if (at(p, TK_DOTDOT)) {
            s->u.forr.start = first;
            expect(p, TK_DOTDOT, "'..' in range for");
            s->u.forr.end = parse_expr(p);
        } else {
            /* slice iteration: for (let x in slice_or_array_or_str) */
            s->kind = ST_FOR_EACH;
            s->u.foreach.iter = first;
        }
        expect(p, TK_RPAREN, "')' after range");
        const char *opening = tok(p)->start;
        Block *body = parse_block(p);
        if (s->kind == ST_FOR_EACH)
            s->u.foreach.body = body;
        else
            s->u.forr.body = body;
        if (p->view)
            fprintf(p->view, "B %zu %zu %zu\n", offset(p, opening),
                    offset(p, p->prev.start), body->stmts.len);
        eat_semi(p);
        return s;
    }
    case TK_ENUM:
        fatal_at(E0211, sp, "'enum' is not supported in v0.4");
        return NULL;
    default: {
        Stmt *s = stmt_new(ST_EXPR, sp);
        s->u.expr = parse_expr(p);
        expect_semi(p, "';' after expression");
        return s;
    }
    }
}

/* ---- top level ---- */

static Decl *parse_use(Parser *p, Span sp, int exported)
{
    Decl *d = decl_new(DL_USE, sp);
    d->exported = exported;
    d->u.use.alias = NULL;
    advance(p); /* 'use' */
    if (at(p, TK_LT)) {
        /* C header path: raw source slice up to the closing '>' token. */
        advance(p);
        const char *start = tok(p)->start;
        while (!at(p, TK_GT) && !at(p, TK_EOF))
            advance(p);
        if (start == tok(p)->start)
            fatal_at(E0212, tok(p)->span, "empty C header path");
        d->u.use.is_c_header = 1;
        d->u.use.path = str_intern(start, tok(p)->start);
        advance(p); /* '>' */
    } else if (at(p, TK_STR)) {
        d->u.use.is_c_header = 1;
        d->u.use.path = str_intern_c(tok(p)->str_val);
        advance(p);
    } else if (at(p, TK_IDENT)) {
        /* module path: std::io::x recorded verbatim for later phases */
        DA(char) path = {0};
        const char *seg = tok(p)->name;
        const char *last = seg; /* interned name of the final segment */
        while (*seg)
            da_push(&path, *seg++);
        advance(p);
        while (at(p, TK_COLONCOLON)) {
            advance(p);
            /* keyword segments (std::str) carry no .name: use raw text */
            char segbuf[64];
            snprintf(segbuf, sizeof(segbuf), "%.*s",
                     (int)(tok(p)->end - tok(p)->start), tok(p)->start);
            seg = str_intern_c(segbuf);
            const char *sep = "::";
            while (*sep)
                da_push(&path, *sep++);
            last = seg;
            while (*seg)
                da_push(&path, *seg++);
            advance(p);
        }
        da_push(&path, '\0');
        d->u.use.is_c_header = 0;
        d->u.use.path = path.items;
        d->u.use.alias = last; /* default alias: last module segment */
    } else {
        fatal_at(E0212, tok(p)->span, "expected '<header.h>', \"header.h\" or "
                 "module path after 'use'");
    }
    if (at(p, TK_AS)) {
        advance(p);
        if (!at(p, TK_IDENT))
            fatal_at(E0212, tok(p)->span, "expected alias name after 'as'");
        d->u.use.alias = tok(p)->name;
        advance(p);
    } else if (d->u.use.is_c_header) {
        fatal_at(E0212, tok(p)->span, "C header imports require 'as <alias>'");
    }
    expect_semi(p, "';' after use declaration");
    return d;
}

static Decl *parse_type_decl(Parser *p, Span sp, int exported)
{
    advance(p); /* 'type' */
    if (!at(p, TK_IDENT))
        fatal_at(E0203, tok(p)->span, "expected type name");
    Decl *d = decl_new(DL_TYPE, sp);
    d->exported = exported;
    d->u.type.name = tok(p)->name;
    advance(p);
    if (at(p, TK_LBRACKET)) {
        advance(p);
        for (;;) {
            if (!at(p, TK_IDENT))
                fatal_at(E0207, tok(p)->span, "expected type parameter name");
            da_push(&d->u.type.tparams, tok(p)->name);
            advance(p);
            if (at(p, TK_COMMA)) {
                advance(p);
                continue;
            }
            break;
        }
        expect(p, TK_RBRACKET, "']' after type parameters");
    }
    expect(p, TK_ASSIGN, "'=' after type name");
    if (at(p, TK_RESOURCE)) {
        d->u.type.is_resource = 1;
        advance(p);
    }
    if (at(p, TK_ENUM)) {
        advance(p);
        d->u.type.is_enum = 1;
        expect(p, TK_LBRACE, "'{' after 'enum'");
        long long next = 0;
        while (!at(p, TK_RBRACE)) {
            if (!at(p, TK_IDENT))
                fatal_at(E0207, tok(p)->span, "expected variant name");
            EnumVariant v;
            memset(&v, 0, sizeof(v));
            v.name = tok(p)->name;
            v.span = tok(p)->span;
            advance(p);
            if (at(p, TK_ASSIGN)) {
                advance(p);
                int neg = 0;
                if (at(p, TK_MINUS)) {
                    neg = 1;
                    advance(p);
                }
                if (!at(p, TK_INT))
                    fatal_at(E0213, tok(p)->span,
                             "enum variant values must be integer literals");
                v.value = (long long)tok(p)->int_val;
                if (neg)
                    v.value = -v.value;
                advance(p);
                next = v.value + 1;
            } else {
                v.value = next;
                next = next + 1;
            }
            da_push(&d->u.type.variants, v);
            if (at(p, TK_COMMA)) {
                advance(p);
                continue;
            }
            break;
        }
        expect(p, TK_RBRACE, "'}'");
        eat_semi(p);
        return d;
    }
    if (at(p, TK_STRUCT)) {
        advance(p);
        expect(p, TK_LBRACE, "'{'");
        while (!at(p, TK_RBRACE)) {
            if (!at(p, TK_IDENT))
                fatal_at(E0207, tok(p)->span, "expected field name");
            Field f;
            f.name = tok(p)->name;
            f.span = tok(p)->span;
            advance(p);
            expect(p, TK_COLON, "':' after field name");
            f.ty = parse_type(p);
            da_push(&d->u.type.fields, f);
            if (at(p, TK_COMMA)) {
                advance(p);
                continue;
            }
            break;
        }
        expect(p, TK_RBRACE, "'}'");
        eat_semi(p);
        return d;
    }
    /* alias form: type Name = T; (primitives, unions, !T error types) */
    d->u.type.fields.len = 0; /* no fields; alias target rides on ret? */
    Type *alias = parse_type(p);
    d->u.type.alias_ty = alias;
    expect_semi(p, "';' after type alias");
    return d;
}

static Decl *parse_fn_decl(Parser *p, Span sp, int exported)
{
    advance(p); /* 'fn' */
    Decl *d = decl_new(DL_FN, sp);
    d->exported = exported;
    if (at(p, TK_LPAREN)) {
        /* receiver method: fn (self: RecvType) name(...) */
        advance(p);
        Param recv;
        memset(&recv, 0, sizeof(recv));
        if (!at(p, TK_IDENT))
            fatal_at(E0207, tok(p)->span, "expected receiver name");
        recv.name = tok(p)->name;
        recv.span = tok(p)->span;
        advance(p);
        expect(p, TK_COLON, "':' after receiver name");
        recv.ty = parse_type(p);
        d->u.fn.recv = zalloc(sizeof(Param));
        *d->u.fn.recv = recv;
        expect(p, TK_RPAREN, "')' after receiver type");
        if (!at(p, TK_IDENT))
            fatal_at(E0207, tok(p)->span, "expected method name");
        /* receiver structs name their methods: Vec__push, Point__len */
        Type *sname = recv.ty;
        while (sname) {
            if (sname->kind == TY_REF || sname->kind == TY_MUTREF)
                sname = sname->base;
            else if (sname->kind == TY_INST)
                sname = type_struct(sname->name);
            else
                break;
        }
        if (!sname || sname->kind != TY_STRUCT || !sname->name)
            fatal_at(E0214, recv.span, "receiver must be a struct type");
        char mangled[256];
        snprintf(mangled, sizeof(mangled), "%s__%s", sname->name,
                 tok(p)->name);
        d->u.fn.name = str_intern_c(mangled);
        d->u.fn.sname = sname->name;
        d->u.fn.mname = tok(p)->name;
    }
    if (!at(p, TK_IDENT))
        fatal_at(E0207, tok(p)->span, "expected function name");
    if (!d->u.fn.name)
        d->u.fn.name = tok(p)->name;
    advance(p);
    if (at(p, TK_LBRACKET)) {
        advance(p);
        for (;;) {
            if (!at(p, TK_IDENT))
                fatal_at(E0207, tok(p)->span, "expected type parameter name");
            da_push(&d->u.fn.tparams, tok(p)->name);
            advance(p);
            if (at(p, TK_COMMA)) {
                advance(p);
                continue;
            }
            break;
        }
        expect(p, TK_RBRACKET, "']' after type parameters");
    }
    expect(p, TK_LPAREN, "'(' after function name");
    if (!at(p, TK_RPAREN)) {
        for (;;) {
            if (!at(p, TK_IDENT))
                fatal_at(E0207, tok(p)->span, "expected parameter name");
            Param pm;
            pm.name = tok(p)->name;
            pm.span = tok(p)->span;
            advance(p);
            expect(p, TK_COLON, "':' after parameter name");
            pm.ty = parse_type(p);
            da_push(&d->u.fn.params, pm);
            if (at(p, TK_COMMA)) {
                advance(p);
                if (at(p, TK_RPAREN))
                    break;
                continue;
            }
            break;
        }
    }
    expect(p, TK_RPAREN, "')'");
    if (at_type_start(p))
        d->u.fn.ret = parse_type(p);
    else
        d->u.fn.ret = type_prim(TY_VOID);
    d->api_end = p->prev.end;
    expect(p, TK_ASSIGN, "'=' before function body");
    d->u.fn.body = parse_block(p);
    eat_semi(p);
    return d;
}

static void parse_top_level_decl(Parser *p, Program *prog)
{
    Span sp = tok(p)->span;
    int exported = 0;
    if (at(p, TK_EXPORT)) {
        exported = 1;
        advance(p);
    }
    switch (kind(p)) {
    case TK_USE: {
        Decl *decl = parse_use(p, sp, exported);
        da_push(&prog->decls, decl);
        emit_decl_view(p, decl);
        break;
    }
    case TK_TYPE: {
        Decl *decl = parse_type_decl(p, sp, exported);
        da_push(&prog->decls, decl);
        emit_decl_view(p, decl);
        break;
    }
    case TK_FN: {
        Decl *decl = parse_fn_decl(p, sp, exported);
        da_push(&prog->decls, decl);
        emit_decl_view(p, decl);
        break;
    }
    case TK_TEST: {
        /* test "desc" { ... }: checked always, run only in --test mode */
        advance(p);
        Decl *d = decl_new(DL_TEST, sp);
        if (!at(p, TK_STR))
            fatal_at(E0207, tok(p)->span,
                     "expected test description string");
        d->u.test.desc = str_intern_c(tok(p)->str_val);
        advance(p);
        d->u.test.body = parse_block(p);
        eat_semi(p);
        da_push(&prog->decls, d);
        emit_decl_view(p, d);
        break;
    }
    default:
        fatal_at(E0215, sp, "expected 'use', 'type' or 'fn' at top level, "
                 "found %s", tok_desc(p));
    }
}

static void parse_program_impl(const char *src, const char *file, Program *prog,
                               FILE *view, int view_version)
{
    Parser *p = zalloc(sizeof(Parser));
    p->source = src;
    p->view = view;
    p->view_version = view_version;
    p->bounded = view != NULL;
    lex_init(&p->lx, src, file);
    advance(p);
    while (!at(p, TK_EOF)) {
        Span sp = tok(p)->span;
        int exported = 0;
        if (at(p, TK_EXPORT)) {
            exported = 1;
            advance(p);
        }
        switch (kind(p)) {
        case TK_USE: {
            Decl *decl = parse_use(p, sp, exported);
            da_push(&prog->decls, decl);
            emit_decl_view(p, decl);
            break;
        }
        case TK_TYPE: {
            Decl *decl = parse_type_decl(p, sp, exported);
            da_push(&prog->decls, decl);
            emit_decl_view(p, decl);
            break;
        }
        case TK_FN: {
            Decl *decl = parse_fn_decl(p, sp, exported);
            da_push(&prog->decls, decl);
            emit_decl_view(p, decl);
            break;
        }
        case TK_TEST: {
            /* test "desc" { ... }: checked always, run only in --test mode */
            advance(p);
            Decl *d = decl_new(DL_TEST, sp);
            if (!at(p, TK_STR))
                fatal_at(E0207, tok(p)->span,
                         "expected test description string");
            d->u.test.desc = str_intern_c(tok(p)->str_val);
            advance(p);
            d->u.test.body = parse_block(p);
            eat_semi(p);
            da_push(&prog->decls, d);
            emit_decl_view(p, d);
            break;
        }
        default:
            fatal_at(E0215, sp, "expected 'use', 'type' or 'fn' at top level, "
                     "found %s", tok_desc(p));
        }
    }
}

static int recoverable_parse_error(const char *code)
{
    return code && strncmp(code, "E02", 3) == 0;
}

static size_t parse_program_view_recovering(const char *src, const char *file,
                                            Program *prog, FILE *view,
                                            int view_version)
{
    Parser *p = zalloc(sizeof(Parser));
    p->source = src;
    p->view = view;
    p->view_version = view_version;
    p->bounded = 1;
    lex_init(&p->lx, src, file);
    size_t source_len = strlen(src);
    size_t error_count = 0;

    DiagTrap *initial = calloc(1, sizeof(*initial));
    if (!initial) {
        Diagnostic error = {0};
        error.code = "LIMIT";
        error.message = "Out of memory while initializing syntax recovery";
        emit_view_error(view, src, source_len, &error);
        return 1;
    }
    diag_trap_push(initial);
    if (setjmp(initial->env) != 0) {
        Diagnostic error = initial->diagnostic;
        diag_trap_pop(initial);
        emit_view_error(view, src, source_len, &error);
        free(initial);
        return 1;
    }
    advance(p);
    diag_trap_pop(initial);
    free(initial);

    while (!at(p, TK_EOF)) {
        const char *failed_start = tok(p)->start;
        size_t depth_before = p->depth;
        DiagTrap *trap = calloc(1, sizeof(*trap));
        if (!trap) {
            Diagnostic error = {0};
            error.code = "LIMIT";
            error.message = "Out of memory while parsing syntax view";
            error.primary.file = tok(p)->span.file;
            error.primary.line = (int)tok(p)->span.line;
            error.primary.col = (int)tok(p)->span.col;
            error.primary.len = (int)(tok(p)->span.end - tok(p)->span.start);
            error.primary.src_ptr = tok(p)->span.start;
            emit_view_error(view, src, source_len, &error);
            return error_count + 1;
        }
        diag_trap_push(trap);
        if (setjmp(trap->env) != 0) {
            Diagnostic error = trap->diagnostic;
            char code[32];
            char message[sizeof(trap->message)];
            snprintf(code, sizeof(code), "%s",
                     error.code ? error.code : "LIMIT");
            snprintf(message, sizeof(message), "%s",
                     error.message ? error.message : "Syntax parsing failed.");
            error.code = code;
            error.message = message;
            int can_recover = recoverable_parse_error(code);
            diag_trap_pop(trap);
            free(trap);
            p->depth = depth_before;
            emit_view_error(view, src, source_len, &error);
            ++error_count;
            if (!can_recover)
                return error_count;
            if (!recover_to_decl(p, failed_start, source_len, &error_count))
                return error_count;
            continue;
        }
        parse_top_level_decl(p, prog);
        diag_trap_pop(trap);
        free(trap);
    }
    return error_count;
}

size_t parse_program_view_v3(const char *src, const char *file, Program *prog,
                             FILE *view)
{
    return parse_program_view_recovering(src, file, prog, view, 3);
}

size_t parse_program_view_v4(const char *src, const char *file, Program *prog,
                             FILE *view)
{
    return parse_program_view_recovering(src, file, prog, view, 4);
}


void parse_program(const char *src, const char *file, Program *prog)
{
    parse_program_impl(src, file, prog, NULL, 0);
}

void parse_program_view(const char *src, const char *file, Program *prog, FILE *view)
{
    parse_program_impl(src, file, prog, view, 1);
}

void parse_program_view_v2(const char *src, const char *file, Program *prog,
                           FILE *view)
{
    parse_program_impl(src, file, prog, view, 2);
}
