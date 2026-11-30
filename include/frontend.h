/*
 * Copyright (c) 2026 entropiee and contributors
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 *
 * 1. Redistributions of source code must retain the above copyright notice,
 *    this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
 * LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 * POSSIBILITY OF SUCH DAMAGE.
 */

#ifndef ZOV_FRONTEND_H
#define ZOV_FRONTEND_H

#include <stddef.h>

#define ZOV_FRONTEND_API_VERSION 1

typedef struct ZovFrontendCursor ZovFrontendCursor;

/*
 * Preview API: this initial version exposes tokenization only. Lexical errors
 * are returned as structured diagnostics. Parser recovery and semantic
 * analysis are not part of this interface yet.
 *
 * Borrowed byte ranges into the source passed to zov_frontend_cursor_new.
 * Offsets are zero-based byte offsets, not Unicode code-point positions.
 * The leading-trivia range includes all original bytes skipped before this
 * token, including comments and whitespace. For EOF it includes trailing
 * trivia. Keep the source and file name alive and unchanged until the cursor
 * is destroyed.
 */
typedef struct ZovFrontendToken {
    const char *kind;
    size_t start_offset;
    size_t end_offset;
    size_t leading_trivia_start;
    size_t leading_trivia_end;
    size_t line; /* one-based */
    size_t column; /* one-based byte column */
} ZovFrontendToken;

typedef struct ZovFrontendDiagnostic {
    const char *file;
    const char *code;
    const char *message;
    size_t start_offset;
    size_t end_offset;
    size_t line; /* one-based */
    size_t column; /* one-based byte column */
} ZovFrontendDiagnostic;

/* Returns the version of this preview tooling interface. */
int zov_frontend_api_version(void);

/* source must be NUL-terminated and remain alive and unchanged. */
ZovFrontendCursor *zov_frontend_cursor_new(const char *source,
                                           const char *file);
void zov_frontend_cursor_free(ZovFrontendCursor *cursor);

/* Returns 1 and fills out for each token, including one final TK_EOF token;
 * returns 0 after EOF has been yielded. `out` may not be NULL. */
int zov_frontend_cursor_next(ZovFrontendCursor *cursor,
                             ZovFrontendToken *out);

/* Returns 1 and fills out if lexing failed; diagnostic strings remain valid
 * until the cursor is destroyed. */
int zov_frontend_cursor_diagnostic(const ZovFrontendCursor *cursor,
                                   ZovFrontendDiagnostic *out);

#endif /* ZOV_FRONTEND_H */
