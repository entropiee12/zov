/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 entropiee and contributors
 */

#include "analysis.h"

#include <assert.h>
#include <string.h>

static size_t read_stream(FILE *f, char *buf, size_t cap)
{
    assert(cap > 0);
    assert(fflush(f) == 0);
    assert(fseek(f, 0, SEEK_SET) == 0);
    size_t n = fread(buf, 1, cap - 1, f);
    buf[n] = '\0';
    return n;
}

int main(void)
{
    assert(zov_analysis_api_version() == 1);
    assert(ZOV_DIAGNOSTIC_SCHEMA_VERSION == 2);
    const char source[] = "let value = 12345; value;";
    Program program;
    Decl fn;
    Block body;
    Stmt stmt;
    Expr identifier;
    Type i32;
    Stmt *stmts[] = { &stmt };
    Decl *decls[] = { &fn };
    memset(&program, 0, sizeof(program));
    memset(&fn, 0, sizeof(fn));
    memset(&body, 0, sizeof(body));
    memset(&stmt, 0, sizeof(stmt));
    memset(&identifier, 0, sizeof(identifier));
    memset(&i32, 0, sizeof(i32));
    i32.kind = TY_I32;
    identifier.kind = EX_IDENT;
    identifier.span.start = source + 19;
    identifier.span.end = source + 24;
    identifier.type = &i32;
    identifier.resolved_name = "value";
    identifier.resolved_decl.start = source + 4;
    identifier.resolved_decl.end = source + 9;
    identifier.resolved_kind = ZOV_SYMBOL_VARIABLE;
    identifier.resolved_mutable = 1;
    stmt.kind = ST_EXPR;
    stmt.u.expr = &identifier;
    body.stmts.items = stmts;
    body.stmts.len = 1;
    fn.kind = DL_FN;
    fn.u.fn.body = &body;
    program.decls.items = decls;
    program.decls.len = 1;
    ZovSemanticQuery query;
    assert(zov_semantic_query_at(&program, source, strlen(source), 20, &query));
    assert(query.start_offset == 19 && query.end_offset == 24);
    assert(strcmp(query.type_name, "i32") == 0);
    assert(strcmp(query.symbol_name, "value") == 0);
    assert(query.symbol_kind == ZOV_SYMBOL_VARIABLE);
    assert(query.mutable_binding);
    assert(query.declaration_start == 4 && query.declaration_end == 9);
    assert(query.ownership == ZOV_OWNERSHIP_COPY);
    assert(!zov_semantic_query_at(&program, source, strlen(source), 0, &query));

    /* The parser can preserve just the start for an identifier. */
    identifier.span.end = identifier.span.start;
    assert(zov_semantic_query_at(&program, source, strlen(source), 23, &query));
    assert(query.start_offset == 19 && query.end_offset == 24);
    assert(!zov_semantic_query_at(&program, source, 21, 20, &query));
    assert(identifier.span.start == identifier.span.end);

    FILE *view = tmpfile();
    char report[256];
    assert(view);
    assert(!zov_analysis_write_view_v1(view, &program, source, strlen(source)));
    read_stream(view, report, sizeof(report));
    assert(strcmp(report, "ZOV-ANALYSIS 1 25\nV 19 24 4 integer 1 1\nEND 1\n") == 0);
    fclose(view);

    ZovDiagnosticSpan primary = {
        "src/main.zov", 8, 9, 1, 9, 1, 10
    };
    ZovDiagnosticSpan related = {
        "src/lib.zov", 20, 22, 3, 1, 3, 3
    };
    ZovDiagnosticSuggestion suggestions[] = {
        {"consider renaming", ZOV_APPLICABILITY_ADVISORY, primary, NULL},
        {"rename safely", ZOV_APPLICABILITY_MACHINE, primary, "_x"}
    };
    ZovDiagnostic d;
    memset(&d, 0, sizeof(d));
    d.kind = ZOV_DIAGNOSTIC_LINT;
    d.id = "ZL1001";
    d.severity = ZOV_SEVERITY_WARNING;
    d.message = "unused \"binding\"";
    d.has_location = 1;
    d.location = primary;
    d.related = &related;
    d.related_count = 1;
    d.suggestions = suggestions;
    d.suggestion_count = 2;

    FILE *f = tmpfile();
    assert(f != NULL);
    assert(zov_diagnostic_write_jsonl_v2(f, &d) == 0);
    char buf[8192];
    assert(read_stream(f, buf, sizeof(buf)) > 0);
    assert(strstr(buf, "\"version\":2") != NULL);
    assert(strstr(buf, "\"kind\":\"lint\"") != NULL);
    assert(strstr(buf, "unused \\\"binding\\\"") != NULL);
    assert(strstr(buf, "\"start\":8,\"end\":9") != NULL);
    assert(strstr(buf, "\"applicability\":\"advisory\"") != NULL);
    assert(strstr(buf, "\"applicability\":\"machine-applicable\"") != NULL);
    fclose(f);

    f = tmpfile();
    assert(f != NULL);
    assert(zov_diagnostic_write_sarif(f, &d, 1) == 0);
    assert(read_stream(f, buf, sizeof(buf)) > 0);
    assert(strstr(buf, "\"version\":\"2.1.0\"") != NULL);
    assert(strstr(buf, "\"ruleId\":\"ZL1001\"") != NULL);
    assert(strstr(buf, "\"byteOffset\":8,\"byteLength\":1") != NULL);
    assert(strstr(buf, "\"relatedLocations\"") != NULL);
    assert(strstr(buf, "\"fixes\"") != NULL);
    fclose(f);

    primary.end = 7;
    d.location = primary;
    d.related_count = 0;
    d.suggestion_count = 0;
    f = tmpfile();
    assert(f != NULL);
    assert(zov_diagnostic_write_jsonl_v2(f, &d) != 0);
    fclose(f);
    return 0;
}
