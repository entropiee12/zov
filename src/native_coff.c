/* SPDX-License-Identifier: GPL-3.0-only */
#include "native_coff.h"

#if defined(_WIN32) && (defined(__x86_64__) || defined(_M_X64))
#include "native_lower.h"
#include "native_x86.h"
#include "platform.h"

#include <errno.h>
#include <fcntl.h>
#include <io.h>
#include <process.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <windows.h>

enum {
    COFF_MACHINE_AMD64 = 0x8664,
    COFF_REL_AMD64_REL32 = 0x0004,
    COFF_SCN_CODE = 0x00000020,
    COFF_SCN_EXECUTE = 0x20000000,
    COFF_SCN_READ = 0x40000000,
    COFF_SCN_ALIGN_16 = 0x00500000,
    COFF_SYM_EXTERNAL = 2,
    COFF_SYM_STATIC = 3,
    COFF_SYM_FUNCTION = 0x20,
    COFF_HEADER_SIZE = 20,
    COFF_SECTION_SIZE = 40,
    COFF_RELOCATION_SIZE = 10,
    COFF_SYMBOL_SIZE = 18,
};

typedef struct {
    const char *name;
    uint32_t value;
    int16_t section;
    uint16_t type;
    uint8_t storage;
    uint32_t string_offset;
} CoffSymbol;

static bool write_u16(FILE *stream, uint16_t value)
{
    uint8_t bytes[2] = {(uint8_t)value, (uint8_t)(value >> 8)};
    return fwrite(bytes, sizeof(bytes), 1, stream) == 1;
}

static bool write_u32(FILE *stream, uint32_t value)
{
    uint8_t bytes[4] = {
        (uint8_t)value, (uint8_t)(value >> 8),
        (uint8_t)(value >> 16), (uint8_t)(value >> 24)
    };
    return fwrite(bytes, sizeof(bytes), 1, stream) == 1;
}

static bool write_symbol_name(FILE *stream, const CoffSymbol *symbol)
{
    size_t length = strlen(symbol->name);
    if (length <= 8) {
        char name[8] = {0};
        memcpy(name, symbol->name, length);
        return fwrite(name, sizeof(name), 1, stream) == 1;
    }
    return write_u32(stream, 0) && write_u32(stream, symbol->string_offset);
}

static bool write_object(FILE *stream, const NirProgram *program,
                         const uint8_t *text, size_t text_length,
                         const NirNativeFunction *functions,
                         const NirNativeRelocation *relocations,
                         size_t relocation_count)
{
    size_t function_count = program->function_count;
    if (text_length > UINT32_MAX || function_count > UINT32_MAX ||
        relocation_count > UINT16_MAX || function_count > SIZE_MAX - relocation_count)
        return false;

    const char **imports = relocation_count
                               ? calloc(relocation_count, sizeof(*imports)) : NULL;
    size_t import_count = 0;
    if (relocation_count && !imports)
        return false;
    for (size_t r = 0; r < relocation_count; ++r) {
        if (!relocations[r].symbol || !*relocations[r].symbol)
            goto failure;
        size_t i = 0;
        while (i < import_count && strcmp(imports[i], relocations[r].symbol) != 0)
            ++i;
        if (i == import_count)
            imports[import_count++] = relocations[r].symbol;
    }
    if (function_count + import_count > UINT32_MAX ||
        function_count + import_count > SIZE_MAX / sizeof(CoffSymbol))
        goto failure;
    size_t symbol_count = function_count + import_count;
    CoffSymbol *symbols = calloc(symbol_count ? symbol_count : 1, sizeof(*symbols));
    if (!symbols)
        goto failure;

    uint64_t string_size = 4;
    for (size_t f = 0; f < function_count; ++f) {
        const NirFunction *fn = &program->functions[f];
        if (!fn->name || !*fn->name || functions[f].offset > UINT32_MAX)
            goto symbol_failure;
        bool external = fn->exported || strcmp(fn->name, "main") == 0;
        symbols[f] = (CoffSymbol){
            .name = fn->name,
            .value = (uint32_t)functions[f].offset,
            .section = 1,
            .type = COFF_SYM_FUNCTION,
            .storage = external ? COFF_SYM_EXTERNAL : COFF_SYM_STATIC,
        };
    }
    for (size_t i = 0; i < import_count; ++i) {
        symbols[function_count + i] = (CoffSymbol){
            .name = imports[i],
            .section = 0,
            .storage = COFF_SYM_EXTERNAL,
        };
    }
    for (size_t i = 0; i < symbol_count; ++i) {
        size_t length = strlen(symbols[i].name);
        if (length > 8) {
            if (length >= UINT32_MAX ||
                string_size + length + 1 > UINT32_MAX)
                goto symbol_failure;
            symbols[i].string_offset = (uint32_t)string_size;
            string_size += length + 1;
        }
    }

    uint64_t raw_offset = COFF_HEADER_SIZE + COFF_SECTION_SIZE;
    uint64_t relocation_offset = raw_offset + text_length;
    uint64_t symbol_offset = relocation_offset +
                             relocation_count * COFF_RELOCATION_SIZE;
    uint64_t string_offset = symbol_offset + symbol_count * COFF_SYMBOL_SIZE;
    if (string_offset > UINT32_MAX || string_size > UINT32_MAX - string_offset)
        goto symbol_failure;

    uint8_t *relocated_text = text_length ? malloc(text_length) : NULL;
    if (text_length && !relocated_text)
        goto symbol_failure;
    if (text_length)
        memcpy(relocated_text, text, text_length);
    for (size_t r = 0; r < relocation_count; ++r) {
        size_t import = 0;
        while (import < import_count &&
               strcmp(imports[import], relocations[r].symbol) != 0)
            ++import;
        size_t offset = relocations[r].offset;
        if (import == import_count || offset > text_length ||
            text_length - offset < 4 || function_count + import > UINT32_MAX) {
            free(relocated_text);
            goto symbol_failure;
        }
        /* IMAGE_REL_AMD64_REL32 is based at the displacement field; the x86
         * call instruction uses the address after that four-byte field. */
        relocated_text[offset] = 0xfc;
        relocated_text[offset + 1] = 0xff;
        relocated_text[offset + 2] = 0xff;
        relocated_text[offset + 3] = 0xff;
    }

    bool ok = write_u16(stream, COFF_MACHINE_AMD64) &&
              write_u16(stream, 1) && write_u32(stream, 0) &&
              write_u32(stream, (uint32_t)symbol_offset) &&
              write_u32(stream, (uint32_t)symbol_count) &&
              write_u16(stream, 0) && write_u16(stream, 0) &&
              fwrite(".text\0\0\0", 8, 1, stream) == 1 &&
              write_u32(stream, (uint32_t)text_length) &&
              write_u32(stream, 0) && write_u32(stream, (uint32_t)text_length) &&
              write_u32(stream, (uint32_t)raw_offset) &&
              write_u32(stream, relocation_count ? (uint32_t)relocation_offset : 0) &&
              write_u32(stream, 0) && write_u16(stream, (uint16_t)relocation_count) &&
              write_u16(stream, 0) &&
              write_u32(stream, COFF_SCN_CODE | COFF_SCN_EXECUTE |
                                  COFF_SCN_READ | COFF_SCN_ALIGN_16);
    if (ok && text_length)
        ok = fwrite(relocated_text, text_length, 1, stream) == 1;
    free(relocated_text);
    for (size_t r = 0; ok && r < relocation_count; ++r) {
        size_t import = 0;
        while (import < import_count &&
               strcmp(imports[import], relocations[r].symbol) != 0)
            ++import;
        ok = import < import_count &&
             write_u32(stream, (uint32_t)relocations[r].offset) &&
             write_u32(stream, (uint32_t)(function_count + import)) &&
             write_u16(stream, COFF_REL_AMD64_REL32);
    }
    for (size_t i = 0; ok && i < symbol_count; ++i) {
        ok = write_symbol_name(stream, &symbols[i]) &&
             write_u32(stream, symbols[i].value) &&
             write_u16(stream, (uint16_t)symbols[i].section) &&
             write_u16(stream, symbols[i].type) &&
             fputc(symbols[i].storage, stream) != EOF && fputc(0, stream) != EOF;
    }
    if (ok)
        ok = write_u32(stream, (uint32_t)string_size);
    for (size_t i = 0; ok && i < symbol_count; ++i) {
        if (symbols[i].string_offset)
            ok = fwrite(symbols[i].name, strlen(symbols[i].name) + 1, 1,
                        stream) == 1;
    }
    free(symbols);
    free(imports);
    return ok && !ferror(stream);

symbol_failure:
    free(symbols);
failure:
    free(imports);
    return false;
}

static int create_temporary_object(const char *output, bool object_only,
                                   char *path, size_t capacity)
{
    static unsigned long sequence;
    const char *directory = object_only ? output : zov_tmp_dir();
    size_t base = strlen(directory);
    if (base + 80 > capacity)
        return -1;
    for (unsigned attempt = 0; attempt < 100; ++attempt) {
        unsigned long id = ++sequence;
        if (object_only) {
            snprintf(path, capacity, "%s.zov-%lu-%lu.o", directory,
                     (unsigned long)GetCurrentProcessId(), id);
        } else {
            snprintf(path, capacity, "%szov-native-%lu-%lu.o", directory,
                     (unsigned long)GetCurrentProcessId(), id);
        }
        int fd = _open(path, _O_CREAT | _O_EXCL | _O_BINARY | _O_WRONLY,
                       _S_IREAD | _S_IWRITE);
        if (fd >= 0)
            return fd;
        if (errno != EEXIST)
            return -1;
    }
    return -1;
}

static bool link_object(const char *object, const char *output)
{
    const char *cc = zov_cc();
    const char *arguments[] = {cc, "-o", output, object, NULL};
    intptr_t status = _spawnvp(_P_WAIT, cc, arguments);
    if (status == -1)
        perror(cc);
    return status == 0;
}

bool native_coff_supported(void)
{
    return true;
}

int native_coff_compile(const Program *program, const char *output,
                        bool object_only, NirOptLevel opt_level,
                        bool debug_info)
{
    if (debug_info) {
        fprintf(stderr, "zovc: native COFF debug information is not supported yet\n");
        return 1;
    }
    NirProgram ir;
    NirLowerError lower_error;
    if (!nir_lower_checked(program, &ir, &lower_error)) {
        if (lower_error.span.file)
            fprintf(stderr, "%s:%zu:%zu: ", lower_error.span.file,
                    lower_error.span.line, lower_error.span.col);
        fprintf(stderr, "zovc: native backend: %s\n", lower_error.message);
        return 1;
    }
    NirError opt_error;
    if (!nir_optimize(&ir, opt_level, &opt_error)) {
        fprintf(stderr, "zovc: native optimizer: %s\n",
                opt_error.message ? opt_error.message : "invalid IR");
        nir_lower_free(&ir);
        return 1;
    }

    int rc = 1;
    uint8_t *bytes = NULL;
    size_t length = 0, relocation_count = 0;
    NirNativeFunction *functions = NULL;
    NirNativeRelocation *relocations = NULL;
    NirError emit_error;
    if (!nir_x86_emit_program_for_abi(
            &ir, NIR_X86_ABI_WINDOWS, &bytes, &length, &functions,
            &relocations, &relocation_count, &emit_error)) {
        fprintf(stderr, "zovc: native backend: %s\n", emit_error.message);
        goto cleanup;
    }

    size_t path_capacity = object_only ? strlen(output) + 80 : 2048;
    char *temporary = malloc(path_capacity);
    if (!temporary) {
        fprintf(stderr, "zovc: native backend: out of memory creating object\n");
        goto cleanup;
    }
    int fd = create_temporary_object(output, object_only, temporary,
                                     path_capacity);
    if (fd < 0) {
        perror("zovc: native backend: cannot create temporary COFF object");
        free(temporary);
        goto cleanup;
    }
    FILE *stream = _fdopen(fd, "wb");
    if (!stream) {
        _close(fd);
        _unlink(temporary);
        free(temporary);
        goto cleanup;
    }
    bool ok = write_object(stream, &ir, bytes, length, functions,
                           relocations, relocation_count);
    if (fclose(stream) != 0)
        ok = false;
    if (!ok) {
        fprintf(stderr, "zovc: native backend: could not write COFF object\n");
        _unlink(temporary);
    } else if (object_only) {
        if (rename(temporary, output) == 0)
            rc = 0;
        else {
            perror(output);
            _unlink(temporary);
        }
    } else if (link_object(temporary, output)) {
        rc = 0;
        _unlink(temporary);
    } else {
        fprintf(stderr, "zovc: native backend: linking failed\n");
        _unlink(temporary);
    }
    free(temporary);

cleanup:
    free(relocations);
    free(functions);
    free(bytes);
    nir_lower_free(&ir);
    return rc;
}

#else

bool native_coff_supported(void)
{
    return false;
}

int native_coff_compile(const Program *program, const char *output,
                        bool object_only, NirOptLevel opt_level,
                        bool debug_info)
{
    (void)program;
    (void)output;
    (void)object_only;
    (void)opt_level;
    (void)debug_info;
    return 1;
}

#endif
