/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 entropiee and contributors
 */

#include "analysis.h"

#include <stdint.h>

int zov_analysis_api_version(void)
{
    return ZOV_ANALYSIS_API_VERSION;
}

typedef struct QueryWalk {
    const char *source;
    size_t source_length;
    size_t offset;
    size_t width;
    const Expr *expr;
    FILE *out;
    size_t records;
} QueryWalk;

static int source_range(const QueryWalk *q, const char *start,
                        const char *end, size_t *a, size_t *b)
{
    uintptr_t base = (uintptr_t)q->source;
    uintptr_t limit = base + q->source_length;
    uintptr_t first = (uintptr_t)start;
    uintptr_t last = (uintptr_t)end;
    if (limit < base || first < base || first > limit || last < first
        || last > limit)
        return 0;
    *a = (size_t)(first - base);
    *b = (size_t)(last - base);
    return 1;
}

/* Diagnostic spans on identifiers can be points. Expand a point only
 * when the checked name matches the exact bytes in this source. Keep
 * the AST untouched so diagnostics retain their original call sites. */
static int expression_range(const QueryWalk *q, const Expr *e,
                            size_t *start, size_t *end)
{
    if (!source_range(q, e->span.start, e->span.end, start, end))
        return 0;
    if (e->kind == EX_IDENT && e->resolved_name && *start == *end) {
        size_t length = strlen(e->resolved_name);
        if (length > q->source_length - *start
            || memcmp(q->source + *start, e->resolved_name, length) != 0)
            return 0;
        *end += length;
    }
    return 1;
}

static void query_expr(QueryWalk *q, const Expr *e);
static void query_stmt(QueryWalk *q, const Stmt *s);
static void query_block(QueryWalk *q, const Block *b);

static void query_exprs(QueryWalk *q, Expr *const *items, size_t count)
{
    for (size_t i = 0; i < count; i++)
        query_expr(q, items[i]);
}

static int ownership_of(const Type *type)
{
    if (!type)
        return 0;
    if (type->kind == TY_REF || type->kind == TY_MUTREF)
        return ZOV_OWNERSHIP_BORROWED;
    return type->is_move ? ZOV_OWNERSHIP_LINEAR : ZOV_OWNERSHIP_COPY;
}

static const char *type_class(const Type *type)
{
    if (type->kind == TY_BOOL)
        return "bool";
    if (ty_is_int(type->kind))
        return "integer";
    if (type->kind == TY_F32 || type->kind == TY_F64)
        return "float";
    if (type->kind == TY_PTR)
        return type->nullable ? "nullable-pointer" : "pointer";
    return "other";
}

static void write_reference(QueryWalk *q, const Expr *e)
{
    size_t start, end, decl_start, decl_end;
    if (e->kind != EX_IDENT || !e->type || e->type->kind == TY_UNKNOWN
        || e->resolved_kind != ZOV_SYMBOL_VARIABLE || !e->resolved_name
        || !expression_range(q, e, &start, &end)
        || !source_range(q, e->resolved_decl.start, e->resolved_decl.end,
                         &decl_start, &decl_end)
        || start == end || decl_start == q->source_length
        || strlen(e->resolved_name) != end - start
        || memcmp(q->source + start, e->resolved_name, end - start) != 0)
        return;

    fprintf(q->out, "V %zu %zu %zu %s %d %d\n", start, end,
            decl_start, type_class(e->type),
            !!e->resolved_mutable, ownership_of(e->type));
    q->records++;
}

static void query_expr(QueryWalk *q, const Expr *e)
{
    if (!e)
        return;
    size_t start, end;
    if (q->out)
        write_reference(q, e);
    else if (expression_range(q, e, &start, &end)
             && start <= q->offset && q->offset < end && end - start < q->width) {
        q->width = end - start;
        q->expr = e;
    }
    switch (e->kind) {
    case EX_ASSIGN:
        query_expr(q, e->u.assign.lhs);
        query_expr(q, e->u.assign.rhs);
        break;
    case EX_BINARY:
        query_expr(q, e->u.binary.lhs);
        query_expr(q, e->u.binary.rhs);
        break;
    case EX_UNARY: query_expr(q, e->u.unary.e); break;
    case EX_CALL:
        query_expr(q, e->u.call.callee);
        query_exprs(q, e->u.call.args.items, e->u.call.args.len);
        query_expr(q, e->str_recv);
        break;
    case EX_INDEX:
        query_expr(q, e->u.index.base);
        query_expr(q, e->u.index.index);
        break;
    case EX_CAST: query_expr(q, e->u.cast.e); break;
    case EX_GENERIC: query_expr(q, e->u.generic.base); break;
    case EX_MATCH:
        query_expr(q, e->u.match.scrutinee);
        for (size_t i = 0; i < e->u.match.arms.len; i++) {
            const MatchArm *a = &e->u.match.arms.items[i];
            query_expr(q, a->pat);
            query_expr(q, a->val);
            query_stmt(q, a->jump);
        }
        break;
    case EX_TRY: query_expr(q, e->u.tryy); break;
    case EX_UNWRAP: query_expr(q, e->u.unwrap); break;
    case EX_COERCE: query_expr(q, e->u.coerce.e); break;
    case EX_DEREF: query_expr(q, e->u.deref); break;
    case EX_FIELD: query_expr(q, e->u.field.base); break;
    case EX_STRUCT_LIT:
        for (size_t i = 0; i < e->u.stlit.fields.len; i++)
            query_expr(q, e->u.stlit.fields.items[i].val);
        break;
    case EX_SLICE:
        query_expr(q, e->u.slice.base);
        query_expr(q, e->u.slice.start);
        query_expr(q, e->u.slice.end);
        break;
    case EX_ARR_LIT:
        query_exprs(q, e->u.elems.items, e->u.elems.len);
        break;
    case EX_ORELSE:
        query_expr(q, e->u.orelse.lhs);
        query_expr(q, e->u.orelse.val);
        query_stmt(q, e->u.orelse.jump);
        break;
    case EX_INT: case EX_FLOAT: case EX_STR: case EX_CHAR: case EX_BOOL:
    case EX_NULL: case EX_IDENT: case EX_NS_IDENT:
        break;
    }
}

static void query_stmt(QueryWalk *q, const Stmt *s)
{
    if (!s)
        return;
    switch (s->kind) {
    case ST_LET: query_expr(q, s->u.let.init); break;
    case ST_DEFER: query_stmt(q, s->u.defer); break;
    case ST_IF:
        query_expr(q, s->u.iff.cond);
        query_block(q, s->u.iff.then_blk);
        query_stmt(q, s->u.iff.else_stmt);
        break;
    case ST_WHILE:
        query_expr(q, s->u.whilee.cond);
        query_block(q, s->u.whilee.body);
        break;
    case ST_RETURN: query_expr(q, s->u.ret); break;
    case ST_BREAK: case ST_CONTINUE: break;
    case ST_EXPR: query_expr(q, s->u.expr); break;
    case ST_BLOCK: query_block(q, s->u.block); break;
    case ST_FOR_RANGE:
        query_expr(q, s->u.forr.start);
        query_expr(q, s->u.forr.end);
        query_block(q, s->u.forr.body);
        break;
    case ST_FOR_EACH:
        query_expr(q, s->u.foreach.iter);
        query_block(q, s->u.foreach.body);
        break;
    }
}

static void query_block(QueryWalk *q, const Block *b)
{
    if (!b)
        return;
    for (size_t i = 0; i < b->stmts.len; i++)
        query_stmt(q, b->stmts.items[i]);
}

static void query_program(QueryWalk *q, const Program *program)
{
    for (size_t i = 0; i < program->decls.len; i++) {
        const Decl *d = program->decls.items[i];
        if (d->kind == DL_FN)
            query_block(q, d->u.fn.body);
        else if (d->kind == DL_TEST)
            query_block(q, d->u.test.body);
    }
}

int zov_analysis_write_view_v1(FILE *out, const Program *program,
                               const char *source, size_t source_length)
{
    if (!out || !program || !source)
        return 1;
    QueryWalk walk = {0};
    walk.source = source;
    walk.source_length = source_length;
    walk.out = out;
    fprintf(out, "ZOV-ANALYSIS 1 %zu\n", source_length);
    query_program(&walk, program);
    fprintf(out, "END %zu\n", walk.records);
    return ferror(out) != 0;
}

int zov_semantic_query_at(const Program *program, const char *source,
                          size_t source_length, size_t offset,
                          ZovSemanticQuery *out)
{
    if (!program || !source || !out || offset >= source_length)
        return 0;
    QueryWalk q = {0};
    q.source = source;
    q.source_length = source_length;
    q.offset = offset;
    q.width = (size_t)-1;
    q.expr = NULL;
    query_program(&q, program);
    if (!q.expr)
        return 0;
    size_t start, end;
    if (!expression_range(&q, q.expr, &start, &end))
        return 0;
    memset(out, 0, sizeof(*out));
    out->start_offset = start;
    out->end_offset = end;
    out->type_name = q.expr->type ? type_spelling(q.expr->type) : NULL;
    out->symbol_name = q.expr->resolved_name;
    out->symbol_kind = q.expr->resolved_kind;
    out->mutable_binding = q.expr->resolved_mutable;
    if (q.expr->resolved_name
        && source_range(&q, q.expr->resolved_decl.start,
                        q.expr->resolved_decl.end, &start, &end)) {
        out->declaration_start = start;
        out->declaration_end = end;
    }
    out->ownership = ownership_of(q.expr->type);
    return 1;
}

static int json_string(FILE *out, const char *s)
{
    if (fputc('"', out) == EOF)
        return 1;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        switch (*p) {
        case '"': if (fputs("\\\"", out) == EOF)return 1; break;
        case '\\': if (fputs("\\\\", out) == EOF)return 1; break;
        case '\b': if (fputs("\\b", out) == EOF)return 1; break;
        case '\f': if (fputs("\\f", out) == EOF)return 1; break;
        case '\n': if (fputs("\\n", out) == EOF)return 1; break;
        case '\r': if (fputs("\\r", out) == EOF)return 1; break;
        case '\t': if (fputs("\\t", out) == EOF)return 1; break;
        default:
            if (*p < 0x20) {
                if (fprintf(out, "\\u%04x", (unsigned)*p) < 0)return 1;
            } else if (fputc(*p, out) == EOF)return 1;
        }
    }
    return fputc('"', out) == EOF;
}

static const char *kind_name(ZovDiagnosticKind kind)
{
    switch (kind) {
    case ZOV_DIAGNOSTIC_LINT: return "lint";
    case ZOV_DIAGNOSTIC_COMPILER: return "compiler";
    case ZOV_DIAGNOSTIC_ERROR: return "error";
    }
    return NULL;
}

static const char *severity_name(ZovDiagnosticSeverity severity)
{
    switch (severity) {
    case ZOV_SEVERITY_ERROR: return "error";
    case ZOV_SEVERITY_WARNING: return "warning";
    case ZOV_SEVERITY_NOTE: return "note";
    }
    return NULL;
}

static int span_valid(const ZovDiagnosticSpan *s)
{
    return s && s->path && s->start <= s->end && s->line > 0
           && s->column > 0 && s->end_line > 0 && s->end_column > 0;
}

static int write_span(FILE *out, const ZovDiagnosticSpan *s)
{
    if (!span_valid(s))
        return 1;
    return fputs("{\"path\":", out) == EOF || json_string(out, s->path)
           || fprintf(out, ",\"span\":{\"start\":%lu,\"end\":%lu,"
                      "\"line\":%lu,\"column\":%lu,\"end_line\":%lu,"
                      "\"end_column\":%lu}}",
                      (unsigned long)s->start, (unsigned long)s->end,
                      (unsigned long)s->line, (unsigned long)s->column,
                      (unsigned long)s->end_line,
                      (unsigned long)s->end_column) < 0;
}

int zov_diagnostic_write_jsonl_v2(FILE *out,
                                  const ZovDiagnostic *d)
{
    const char *kind, *severity;
    if (!out || !d || !d->id || !d->message
        || !(kind = kind_name(d->kind))
        || !(severity = severity_name(d->severity))
        || (d->has_location && !span_valid(&d->location))
        || (d->related_count && !d->related)
        || (d->suggestion_count && !d->suggestions))
        return 1;
    if (fprintf(out, "{\"version\":%d,\"kind\":", ZOV_DIAGNOSTIC_SCHEMA_VERSION) < 0
        || json_string(out, kind) || fputs(",\"id\":", out) == EOF
        || json_string(out, d->id) || fputs(",\"severity\":", out) == EOF
        || json_string(out, severity) || fputs(",\"message\":", out) == EOF
        || json_string(out, d->message))
        return 1;
    if (d->has_location) {
        if (fputs(",\"location\":", out) == EOF
            || write_span(out, &d->location))return 1;
    }
    if (d->related_count) {
        if (fputs(",\"related\":[", out) == EOF)return 1;
        for (size_t i = 0; i < d->related_count; i++) {
            if ((i && fputc(',', out) == EOF) || write_span(out, &d->related[i]))
                return 1;
        }
        if (fputc(']', out) == EOF)return 1;
    }
    if (d->suggestion_count) {
        if (fputs(",\"suggestions\":[", out) == EOF)return 1;
        for (size_t i = 0; i < d->suggestion_count; i++) {
            const ZovDiagnosticSuggestion *s = &d->suggestions[i];
            const char *app = s->applicability == ZOV_APPLICABILITY_MACHINE
                            ? "machine-applicable"
                            : s->applicability == ZOV_APPLICABILITY_ADVISORY
                            ? "advisory" : NULL;
            if (!app || !s->message || !span_valid(&s->location)
                || (i && fputc(',', out) == EOF)
                || fputs("{\"message\":", out) == EOF
                || json_string(out, s->message)
                || fputs(",\"applicability\":", out) == EOF
                || json_string(out, app)
                || fputs(",\"location\":", out) == EOF
                || write_span(out, &s->location))return 1;
            if (s->replacement
                && (fputs(",\"replacement\":", out) == EOF
                    || json_string(out, s->replacement)))return 1;
            if (fputc('}', out) == EOF)return 1;
        }
        if (fputc(']', out) == EOF)return 1;
    }
    return fputs("}\n", out) == EOF || ferror(out);
}

static const char *sarif_level(ZovDiagnosticSeverity severity)
{
    switch (severity) {
    case ZOV_SEVERITY_ERROR: return "error";
    case ZOV_SEVERITY_WARNING: return "warning";
    case ZOV_SEVERITY_NOTE: return "note";
    }
    return "none";
}

static int write_sarif_physical_location(FILE *out,
                                         const ZovDiagnosticSpan *s)
{
    if (!span_valid(s))return 1;
    return fputs("\"physicalLocation\":{\"artifactLocation\":{\"uri\":", out) == EOF
           || json_string(out, s->path)
           || fprintf(out, "},\"region\":{\"startLine\":%lu,"
                      "\"startColumn\":%lu,\"endLine\":%lu,"
                      "\"endColumn\":%lu,\"byteOffset\":%lu,"
                      "\"byteLength\":%lu}}",
                      (unsigned long)s->line, (unsigned long)s->column,
                      (unsigned long)s->end_line, (unsigned long)s->end_column,
                      (unsigned long)s->start,
                      (unsigned long)(s->end - s->start)) < 0;
}

static int write_sarif_location(FILE *out, const ZovDiagnosticSpan *s)
{
    return fputc('{', out) == EOF
           || write_sarif_physical_location(out, s)
           || fputc('}', out) == EOF;
}

int zov_diagnostic_write_sarif(FILE *out, const ZovDiagnostic *ds, size_t n)
{
    if (!out || (n && !ds))return 1;
    if (fputs("{\"version\":\"2.1.0\",\"$schema\":"
              "\"https://json.schemastore.org/sarif-2.1.0.json\","
              "\"runs\":[{\"tool\":{\"driver\":{\"name\":\"zov\","
              "\"rules\":[", out) == EOF)return 1;
    size_t rules = 0;
    for (size_t i = 0; i < n; i++) {
        if (!ds[i].id || !ds[i].message || !kind_name(ds[i].kind)
            || !severity_name(ds[i].severity)
            || (ds[i].has_location && !span_valid(&ds[i].location))
            || (ds[i].related_count && !ds[i].related)
            || (ds[i].suggestion_count && !ds[i].suggestions))return 1;
        int seen = 0;
        for (size_t j = 0; j < i; j++)
            if (strcmp(ds[i].id, ds[j].id) == 0)seen = 1;
        if (seen)continue;
        if ((rules && fputc(',', out) == EOF)
            || fputs("{\"id\":", out) == EOF || json_string(out, ds[i].id)
            || fputs(",\"shortDescription\":{\"text\":", out) == EOF
            || json_string(out, ds[i].message) || fputs("}}", out) == EOF)
            return 1;
        rules++;
    }
    if (fputs("]}},\"results\":[", out) == EOF)return 1;
    for (size_t i = 0; i < n; i++) {
        if ((i && fputc(',', out) == EOF)
            || fputs("{\"ruleId\":", out) == EOF
            || json_string(out, ds[i].id)
            || fputs(",\"level\":", out) == EOF
            || json_string(out, sarif_level(ds[i].severity))
            || fputs(",\"message\":{\"text\":", out) == EOF
            || json_string(out, ds[i].message))return 1;
        if (ds[i].has_location) {
            if (fputs("},\"locations\":[", out) == EOF
                || write_sarif_location(out, &ds[i].location)
                || fputc(']', out) == EOF)return 1;
        } else if (fputs("}", out) == EOF)return 1;
        if (ds[i].related_count) {
            if (fputs(",\"relatedLocations\":[", out) == EOF)return 1;
            for (size_t j = 0; j < ds[i].related_count; j++) {
                if (!span_valid(&ds[i].related[j])
                    || (j && fputc(',', out) == EOF)
                    || fprintf(out, "{\"id\":%lu,", (unsigned long)(j + 1)) < 0
                    || write_sarif_physical_location(out, &ds[i].related[j])
                    || fputc('}', out) == EOF)return 1;
            }
            if (fputc(']', out) == EOF)return 1;
        }
        size_t fixes = 0;
        for (size_t j = 0; j < ds[i].suggestion_count; j++)
            if (ds[i].suggestions[j].applicability == ZOV_APPLICABILITY_MACHINE
                && ds[i].suggestions[j].replacement)
                fixes++;
        if (fixes) {
            if (fputs(",\"fixes\":[", out) == EOF)return 1;
            size_t written = 0;
            for (size_t j = 0; j < ds[i].suggestion_count; j++) {
                const ZovDiagnosticSuggestion *s = &ds[i].suggestions[j];
                if (s->applicability != ZOV_APPLICABILITY_MACHINE
                    || !s->replacement)continue;
                if (!s->message || !span_valid(&s->location)
                    || (written++ && fputc(',', out) == EOF)
                    || fputs("{\"description\":{\"text\":", out) == EOF
                    || json_string(out, s->message)
                    || fputs("},\"artifactChanges\":[{\"artifactLocation\":"
                             "{\"uri\":", out) == EOF
                    || json_string(out, s->location.path)
                    || fprintf(out, "},\"replacements\":[{\"deletedRegion\":{"
                               "\"startLine\":%lu,\"startColumn\":%lu,"
                               "\"endLine\":%lu,\"endColumn\":%lu,"
                               "\"byteOffset\":%lu,\"byteLength\":%lu},"
                               "\"insertedContent\":{\"text\":",
                               (unsigned long)s->location.line,
                               (unsigned long)s->location.column,
                               (unsigned long)s->location.end_line,
                               (unsigned long)s->location.end_column,
                               (unsigned long)s->location.start,
                               (unsigned long)(s->location.end - s->location.start)) < 0
                    || json_string(out, s->replacement)
                    || fputs("}}]}]}", out) == EOF)return 1;
            }
            if (fputc(']', out) == EOF)return 1;
        }
        if (fputc('}', out) == EOF)return 1;
    }
    return fputs("]}]}\n", out) == EOF || ferror(out);
}
