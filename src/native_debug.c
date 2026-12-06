/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "native_debug.h"

#ifndef _WIN32
#include "platform.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#if defined(__APPLE__)
#define ZOV_DEBUG_MACHO 1
#if defined(__aarch64__) || defined(__arm64__)
#define ZOV_DEBUG_ARM64 1
#else
#define ZOV_DEBUG_ARM64 0
#endif
#elif defined(__aarch64__)
#define ZOV_DEBUG_MACHO 0
#define ZOV_DEBUG_ARM64 1
#else
#define ZOV_DEBUG_MACHO 0
#define ZOV_DEBUG_ARM64 0
#endif

static bool write_quoted(FILE *stream, const char *text)
{
    if (fputc('"', stream) == EOF)
        return false;
    for (const unsigned char *p = (const unsigned char *)text; *p; ++p) {
        if (*p == '"' || *p == '\\') {
            if (fputc('\\', stream) == EOF || fputc(*p, stream) == EOF)
                return false;
        } else if (*p == '\n' || *p == '\r' || *p == '\t' || *p < 0x20 || *p >= 0x7f) {
            if (fprintf(stream, "\\%03o", *p) < 0)
                return false;
        } else if (fputc(*p, stream) == EOF) {
            return false;
        }
    }
    return fputc('"', stream) != EOF;
}

static bool write_bytes(FILE *stream, const uint8_t *bytes, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        if ((i % 16 == 0 && fputs(".byte ", stream) == EOF) ||
            (i % 16 != 0 && fputc(',', stream) == EOF) ||
            fprintf(stream, "0x%02x", bytes[i]) < 0)
            return false;
        if (i % 16 == 15 || i + 1 == count)
            if (fputc('\n', stream) == EOF)
                return false;
    }
    return true;
}

static size_t source_file_id(const NirProgram *program, size_t function)
{
    const char *path = program->functions[function].source.file;
    size_t id = 2;
    if (!path)
        return 1;
    for (size_t i = 0; i < function; ++i) {
        const char *previous = program->functions[i].source.file;
        if (previous && strcmp(previous, path) == 0)
            return source_file_id(program, i);
        bool seen = false;
        for (size_t j = 0; previous && j < i; ++j) {
            const char *earlier = program->functions[j].source.file;
            if (earlier && strcmp(earlier, previous) == 0) {
                seen = true;
                break;
            }
        }
        if (previous && !seen)
            ++id;
    }
    return id;
}

static bool write_assembly(FILE *stream, const NirProgram *program,
                           const uint8_t *text, size_t text_length,
                           const NirNativeFunction *functions,
                           const NirNativeRelocation *relocations,
                           size_t relocation_count)
{
    if (fputs(".file 1 \"<unknown>\"\n", stream) == EOF)
        return false;
    size_t next_file = 2;
    for (size_t f = 0; f < program->function_count; ++f) {
        const char *path = program->functions[f].source.file;
        if (!path)
            continue;
        bool seen = false;
        for (size_t i = 0; i < f; ++i) {
            const char *previous = program->functions[i].source.file;
            if (previous && strcmp(previous, path) == 0) {
                seen = true;
                break;
            }
        }
        if (!seen) {
            if (next_file > UINT_MAX || fprintf(stream, ".file %zu ", next_file) < 0 ||
                !write_quoted(stream, path) || fputc('\n', stream) == EOF)
                return false;
            ++next_file;
        }
    }
    if (fputs(".text\n", stream) == EOF)
        return false;

    for (size_t f = 0; f < program->function_count; ++f) {
        const NirFunction *function = &program->functions[f];
        size_t begin = functions[f].offset;
        size_t end = begin + functions[f].length;
        if (begin > text_length || end > text_length || end < begin)
            return false;
        if (function->exported || strcmp(function->name, "main") == 0) {
#if ZOV_DEBUG_MACHO
            if (fprintf(stream, ".globl _%s\n", function->name) < 0)
                return false;
#else
            if (fprintf(stream, ".globl %s\n", function->name) < 0)
                return false;
#endif
        }
#if ZOV_DEBUG_MACHO
        if (fprintf(stream, "_%s:\n", function->name) < 0)
            return false;
#else
        if (fprintf(stream, ".type %s,@function\n%s:\n",
                    function->name, function->name) < 0)
            return false;
#endif
        size_t file_id = function->source.file ? source_file_id(program, f) : 1;
        size_t line = function->source.line ? function->source.line : 1;
        size_t column = function->source.column;
        if (fprintf(stream, ".loc %zu %zu %zu\n", file_id, line, column) < 0)
            return false;

        size_t cursor = begin;
        for (size_t r = 0; r < relocation_count; ++r) {
            size_t call = relocations[r].offset;
#if !ZOV_DEBUG_ARM64
            if (!call)
                return false;
            --call;
#endif
            if (call < begin || call >= end)
                continue;
#if ZOV_DEBUG_ARM64
            const size_t width = 4;
#else
            const size_t width = 5;
#endif
            if (call < cursor || width > end - call ||
                !write_bytes(stream, text + cursor, call - cursor))
                return false;
#if ZOV_DEBUG_ARM64
#if ZOV_DEBUG_MACHO
            if (fprintf(stream, "bl _%s\n", relocations[r].symbol) < 0)
                return false;
#else
            if (fprintf(stream, "bl %s\n", relocations[r].symbol) < 0)
                return false;
#endif
#else
#if ZOV_DEBUG_MACHO
            if (fprintf(stream, "call _%s\n", relocations[r].symbol) < 0)
                return false;
#else
            if (fprintf(stream, "call %s\n", relocations[r].symbol) < 0)
                return false;
#endif
#endif
            cursor = call + width;
        }
        if (!write_bytes(stream, text + cursor, end - cursor))
            return false;
#if !ZOV_DEBUG_MACHO
        if (fprintf(stream, ".size %s, .-%s\n", function->name,
                    function->name) < 0)
            return false;
#endif
    }
#if !ZOV_DEBUG_MACHO
    if (fputs(".section .note.GNU-stack,\"\",@progbits\n", stream) == EOF)
        return false;
#endif
    return !ferror(stream);
}

bool native_debug_assemble_object(const NirProgram *program,
                                  const uint8_t *text, size_t text_length,
                                  const NirNativeFunction *functions,
                                  const NirNativeRelocation *relocations,
                                  size_t relocation_count,
                                  const char *object_path)
{
    size_t path_size = strlen(object_path) + sizeof(".asm.XXXXXX");
    char *assembly_path = malloc(path_size);
    if (!assembly_path)
        return false;
    snprintf(assembly_path, path_size, "%s.asm.XXXXXX", object_path);
    int fd = mkstemp(assembly_path);
    if (fd < 0) {
        free(assembly_path);
        return false;
    }
    FILE *stream = fdopen(fd, "w");
    if (!stream) {
        close(fd);
        unlink(assembly_path);
        free(assembly_path);
        return false;
    }
    bool ok = write_assembly(stream, program, text, text_length, functions,
                             relocations, relocation_count);
    if (fclose(stream) != 0)
        ok = false;
    if (!ok) {
        unlink(assembly_path);
        free(assembly_path);
        return false;
    }

    const char *cc = zov_cc();
    pid_t child = fork();
    if (child == 0) {
        execlp(cc, cc, "-g", "-c", "-x", "assembler", "-o",
               object_path, assembly_path, (char *)NULL);
        perror(cc);
        _exit(127);
    }
    if (child < 0) {
        unlink(assembly_path);
        free(assembly_path);
        return false;
    }
    int status;
    pid_t result;
    do {
        result = waitpid(child, &status, 0);
    } while (result < 0 && errno == EINTR);
    unlink(assembly_path);
    free(assembly_path);
    return result == child && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

#else

bool native_debug_assemble_object(const NirProgram *program,
                                  const uint8_t *text, size_t text_length,
                                  const NirNativeFunction *functions,
                                  const NirNativeRelocation *relocations,
                                  size_t relocation_count,
                                  const char *object_path)
{
    (void)program;
    (void)text;
    (void)text_length;
    (void)functions;
    (void)relocations;
    (void)relocation_count;
    (void)object_path;
    return false;
}

#endif
