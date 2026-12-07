// SPDX-License-Identifier: GPL-3.0-only
#include "parser.h"
#include "diag.h"

#define SOURCE_LIMIT (4 * 1024 * 1024)

static void emit_error(const char *code, size_t start, size_t end, const char *message)
{
    printf("E %zu %zu %s ", start, end, code);
    for (const unsigned char *p = (const unsigned char *)message; *p; ++p)
        printf("%02x", (unsigned)*p);
    putchar('\n');
}

int zov_syntax_view(int version)
{
    puts(version == 2 ? "ZOV-SYNTAX 2" : "ZOV-SYNTAX 1");
    char *source = malloc(SOURCE_LIMIT + 2);
    if (!source)
        return 2;
    size_t length = fread(source, 1, SOURCE_LIMIT + 1, stdin);
    if (ferror(stdin)) {
        free(source);
        return 2;
    }
    if (length > SOURCE_LIMIT) {
        emit_error("LIMIT", 0, 0, "Source size limit exceeded (4194304 bytes).");
        free(source);
        return fflush(stdout) == 0 ? 0 : 2;
    }
    char *nul = memchr(source, 0, length);
    if (nul) {
        size_t start = (size_t)(nul - source);
        emit_error("E0101", start, start + 1, "Unexpected NUL byte.");
        free(source);
        return fflush(stdout) == 0 ? 0 : 2;
    }
    source[length] = '\0';

    /* This command owns one syntax parse and exits. AST allocations therefore
       cannot accumulate on behalf of an editor or batch linter. */
    static DiagTrap trap;
    diag_trap_push(&trap);
    if (setjmp(trap.env) == 0) {
        Program program = {0};
        if (version == 2)
            parse_program_view_v2(source, "<stdin>", &program, stdout);
        else
            parse_program_view(source, "<stdin>", &program, stdout);
        puts("OK");
    } else {
        const Diagnostic *error = &trap.diagnostic;
        size_t start = length;
        uintptr_t at = (uintptr_t)error->primary.src_ptr;
        uintptr_t beginning = (uintptr_t)source;
        if (at >= beginning && at - beginning <= length)
            start = (size_t)(at - beginning);
        size_t remaining = length - start;
        size_t width = error->primary.len > 0 ? (size_t)error->primary.len : 0;
        emit_error(error->code ? error->code : "LIMIT", start,
                   start + (width > remaining ? remaining : width),
                   error->message ? error->message : "Syntax parsing failed.");
    }
    diag_trap_pop(&trap);
    free(source);
    return fflush(stdout) == 0 && !ferror(stdout) ? 0 : 2;
}
