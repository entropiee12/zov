/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 entropiee and contributors
 */

#ifndef ZOV_ANALYSIS_H
#define ZOV_ANALYSIS_H

#include "ast.h"

#define ZOV_DIAGNOSTIC_SCHEMA_VERSION 2
#define ZOV_ANALYSIS_API_VERSION 1

int zov_analysis_api_version(void);

typedef enum ZovSemanticSymbolKind {
    ZOV_SYMBOL_VARIABLE = 1,
    ZOV_SYMBOL_FUNCTION = 2,
    ZOV_SYMBOL_NAMESPACE = 3,
    ZOV_SYMBOL_TYPE = 4
} ZovSemanticSymbolKind;

typedef enum ZovOwnershipKind {
    ZOV_OWNERSHIP_COPY = 1,
    ZOV_OWNERSHIP_LINEAR = 2,
    ZOV_OWNERSHIP_BORROWED = 3
} ZovOwnershipKind;

typedef struct ZovSemanticQuery {
    size_t start_offset; /* zero-based, inclusive byte offset */
    size_t end_offset;   /* zero-based, exclusive byte offset */
    size_t declaration_start;
    size_t declaration_end;
    const char *type_name; /* borrowed from AST/type interner */
    const char *symbol_name; /* non-NULL when this is a resolved variable */
    int symbol_kind; /* ZovSemanticSymbolKind, or zero */
    int mutable_binding;
    int ownership; /* ZovOwnershipKind, or zero for an untyped node */
} ZovSemanticQuery;

/* Find the smallest semantically checked expression containing offset.
 * Program and source must be the same, successfully parsed/checked snapshot
 * and remain alive and unchanged. Ranges in this API are byte ranges. */
int zov_semantic_query_at(const Program *program, const char *source,
                          size_t source_length, size_t offset,
                          ZovSemanticQuery *out);

/* Stream primary-source variable references after type and borrow checking.
 * The caller owns the source and output stream. See diagnostic-schema-v2.md
 * for the independent, versioned analysis view and duplicate references. */
int zov_analysis_write_view_v1(FILE *out, const Program *program,
                               const char *source, size_t source_length);

typedef enum ZovDiagnosticKind {
    ZOV_DIAGNOSTIC_LINT,
    ZOV_DIAGNOSTIC_COMPILER,
    ZOV_DIAGNOSTIC_ERROR
} ZovDiagnosticKind;

typedef enum ZovDiagnosticSeverity {
    ZOV_SEVERITY_ERROR,
    ZOV_SEVERITY_WARNING,
    ZOV_SEVERITY_NOTE
} ZovDiagnosticSeverity;

typedef enum ZovApplicability {
    ZOV_APPLICABILITY_ADVISORY,
    ZOV_APPLICABILITY_MACHINE
} ZovApplicability;

typedef struct ZovDiagnosticSpan {
    const char *path;
    size_t start;
    size_t end;
    size_t line;
    size_t column;
    size_t end_line;
    size_t end_column;
} ZovDiagnosticSpan;

typedef struct ZovDiagnosticSuggestion {
    const char *message;
    ZovApplicability applicability;
    ZovDiagnosticSpan location;
    const char *replacement;
} ZovDiagnosticSuggestion;

typedef struct ZovDiagnostic {
    ZovDiagnosticKind kind;
    const char *id;
    ZovDiagnosticSeverity severity;
    const char *message;
    int has_location;
    ZovDiagnosticSpan location;
    const ZovDiagnosticSpan *related;
    size_t related_count;
    const ZovDiagnosticSuggestion *suggestions;
    size_t suggestion_count;
} ZovDiagnostic;

/* JSON Lines v2 and SARIF 2.1.0 adapters. Return 0 on success, nonzero on
* invalid input or I/O failure. Output ordering follows input ordering. */
int zov_diagnostic_write_jsonl_v2(FILE *out,
                                  const ZovDiagnostic *diagnostic);
int zov_diagnostic_write_sarif(FILE *out,
                               const ZovDiagnostic *diagnostics,
                               size_t diagnostic_count);

#endif /* ZOV_ANALYSIS_H */
