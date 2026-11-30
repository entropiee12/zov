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

#include "frontend.h"

#include <assert.h>
#include <string.h>

static int has_bytes(const char *source, size_t start, size_t end,
                     const char *expected)
{
    size_t n = strlen(expected);
    return end >= start && end - start == n
        && memcmp(source + start, expected, n) == 0;
}

static int range_contains(const char *source, size_t start, size_t end,
                          const char *needle)
{
    size_t n = strlen(needle);
    if (end < start || n > end - start)
        return 0;
    for (size_t i = start; i + n <= end; i++)
        if (memcmp(source + i, needle, n) == 0)
            return 1;
    return 0;
}

int main(void)
{
    const char source[] =
        "/* π */ export fn main() i32 = {\n"
        "  // keep this comment\n"
        "  return 7;\n"
        "};\n";
    ZovFrontendCursor *cursor = zov_frontend_cursor_new(source, "fixture.zov");
    assert(cursor != NULL);
    assert(zov_frontend_api_version() == 1);

    ZovFrontendToken token;
    assert(zov_frontend_cursor_next(cursor, &token));
    assert(strcmp(token.kind, "export") == 0);
    assert(has_bytes(source, token.start_offset, token.end_offset, "export"));
    assert(has_bytes(source, token.leading_trivia_start,
                     token.leading_trivia_end, "/* π */ "));
    assert(token.line == 1 && token.column == 10);

    assert(zov_frontend_cursor_next(cursor, &token));
    assert(strcmp(token.kind, "fn") == 0);
    assert(has_bytes(source, token.leading_trivia_start,
                     token.leading_trivia_end, " "));

    int saw_comment = 0;
    int saw_return = 0;
    for (;;) {
        assert(zov_frontend_cursor_next(cursor, &token));
        if (strcmp(token.kind, "return") == 0) {
            saw_return = 1;
            assert(has_bytes(source, token.leading_trivia_start,
                             token.leading_trivia_end,
                             "\n  // keep this comment\n  "));
        }
        if (strcmp(token.kind, "eof") == 0) {
            assert(has_bytes(source, token.leading_trivia_start,
                             token.leading_trivia_end, "\n"));
            break;
        }
        if (range_contains(source, token.leading_trivia_start,
                           token.leading_trivia_end, "// keep this comment"))
            saw_comment = 1;
    }
    assert(saw_return && saw_comment);
    assert(!zov_frontend_cursor_next(cursor, &token));
    zov_frontend_cursor_free(cursor);

    const char invalid[] =
        "export fn main() void = { return \"bad\\q\"; };";
    cursor = zov_frontend_cursor_new(invalid, "invalid.zov");
    assert(cursor != NULL);
    while (zov_frontend_cursor_next(cursor, &token)) {
        /* Consume tokens until the malformed escape is diagnosed. */
    }
    ZovFrontendDiagnostic diagnostic;
    assert(zov_frontend_cursor_diagnostic(cursor, &diagnostic));
    assert(strcmp(diagnostic.code, "E0103") == 0);
    assert(strstr(diagnostic.message, "unknown escape sequence") != NULL);
    assert(diagnostic.start_offset
           == (size_t)(strstr(invalid, "\\q") - invalid));
    assert(diagnostic.end_offset == diagnostic.start_offset + 1);
    zov_frontend_cursor_free(cursor);
    return 0;
}
