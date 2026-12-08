// SPDX-License-Identifier: GPL-3.0-only
#include "parser.h"
#include "diag.h"

#define SOURCE_LIMIT (4 * 1024 * 1024)

static void emit_error(FILE *out, const char *code, size_t start, size_t end,
                       const char *message)
{
    fprintf(out, "E %zu %zu %s ", start, end, code);
    for (const unsigned char *p = (const unsigned char *)message; *p; ++p)
        fprintf(out, "%02x", (unsigned)*p);
    fputc('\n', out);
}

int zov_syntax_view(int version, const char *input_path,
                    const char *output_path)
{
    FILE *in = input_path ? fopen(input_path, "rb") : stdin;
    if (!in) {
        fprintf(stderr, "zov syntax: cannot read input '%s'\n", input_path);
        return 2;
    }
    FILE *out = output_path ? fopen(output_path, "wb") : stdout;
    if (!out) {
        fprintf(stderr, "zov syntax: cannot open output '%s'\n", output_path);
        if (in != stdin)
            fclose(in);
        return 2;
    }

    fprintf(out, "ZOV-SYNTAX %d\n", version);
    char *source = malloc(SOURCE_LIMIT + 2);
    if (!source) {
        fprintf(stderr, "zov syntax: cannot allocate source buffer\n");
        if (in != stdin)
            fclose(in);
        if (out != stdout)
            fclose(out);
        return 2;
    }
    size_t length = fread(source, 1, SOURCE_LIMIT + 1, in);
    if (ferror(in)) {
        fprintf(stderr, "zov syntax: failed while reading input\n");
        free(source);
        if (in != stdin)
            fclose(in);
        if (out != stdout)
            fclose(out);
        return 2;
    }
    if (length > SOURCE_LIMIT) {
        emit_error(out, "LIMIT", 0, 0,
                   "Source size limit exceeded (4194304 bytes).");
        if (version >= 3)
            fputs("END 1\n", out);
        free(source);
        goto finish;
    }
    char *nul = memchr(source, 0, length);
    if (nul) {
        size_t start = (size_t)(nul - source);
        emit_error(out, "E0101", start, start + 1, "Unexpected NUL byte.");
        if (version >= 3)
            fputs("END 1\n", out);
        free(source);
        goto finish;
    }
    source[length] = '\0';

    /* This command owns one syntax parse and exits. AST allocations therefore
       cannot accumulate on behalf of an editor or batch linter. */
    static DiagTrap trap;
    diag_trap_push(&trap);
    if (setjmp(trap.env) == 0) {
        Program program = {0};
        if (version >= 3) {
            size_t errors;
            if (version == 4)
                errors = parse_program_view_v4(
                    source, input_path ? input_path : "<stdin>", &program, out);
            else
                errors = parse_program_view_v3(
                    source, input_path ? input_path : "<stdin>", &program, out);
            fprintf(out, "END %zu\n", errors);
        } else if (version == 2) {
            parse_program_view_v2(source, input_path ? input_path : "<stdin>",
                                  &program, out);
            fputs("OK\n", out);
        } else {
            parse_program_view(source, input_path ? input_path : "<stdin>",
                               &program, out);
            fputs("OK\n", out);
        }
    } else {
        const Diagnostic *error = &trap.diagnostic;
        size_t start = length;
        uintptr_t at = (uintptr_t)error->primary.src_ptr;
        uintptr_t beginning = (uintptr_t)source;
        if (at >= beginning && at - beginning <= length)
            start = (size_t)(at - beginning);
        size_t remaining = length - start;
        size_t width = error->primary.len > 0 ? (size_t)error->primary.len : 0;
        emit_error(out, error->code ? error->code : "LIMIT", start,
                   start + (width > remaining ? remaining : width),
                   error->message ? error->message : "Syntax parsing failed.");
        if (version >= 3)
            fputs("END 1\n", out);
    }
    diag_trap_pop(&trap);
    free(source);
finish:
    if (in != stdin && fclose(in) != 0) {
        fprintf(stderr, "zov syntax: failed to close input\n");
        return 2;
    }
    if (fflush(out) != 0 || ferror(out)) {
        fprintf(stderr, "zov syntax: failed while writing report\n");
        return 2;
    }
    if (out != stdout && fclose(out) != 0) {
        fprintf(stderr, "zov syntax: failed to close report\n");
        return 2;
    }
    return 0;
}
