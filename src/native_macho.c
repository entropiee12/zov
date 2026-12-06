/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "native_macho.h"

#if defined(__APPLE__) && !defined(__ILP32__) && \
    (defined(__x86_64__) || defined(__arm64__) || defined(__aarch64__))
#include "native_aarch64.h"
#include "native_lower.h"
#include "native_debug.h"
#include "native_x86.h"
#include "platform.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define MH_MAGIC_64 0xfeedfacfu
#define MH_OBJECT 1u
#define LC_SEGMENT_64 0x19u
#define LC_SYMTAB 0x02u
#define LC_DYSYMTAB 0x0bu
#define CPU_TYPE_X86_64 0x01000007u
#define CPU_TYPE_ARM64 0x0100000cu
#define CPU_SUBTYPE_X86_64_ALL 3u
#define CPU_SUBTYPE_ARM64_ALL 0u
#define N_EXT 0x01u
#define N_UNDF 0x00u
#define N_SECT 0x0eu
#define S_ATTR_PURE_INSTRUCTIONS 0x80000000u
#define S_ATTR_SOME_INSTRUCTIONS 0x00000400u
#define MACHO_RELOC_BRANCH 2u

#if defined(__x86_64__)
#define ZOV_MACHO_CPU CPU_TYPE_X86_64
#define ZOV_MACHO_SUBTYPE CPU_SUBTYPE_X86_64_ALL
#define ZOV_MACHO_ARM64 0
#define ZOV_MACHO_ALIGN 4u
#else
#define ZOV_MACHO_CPU CPU_TYPE_ARM64
#define ZOV_MACHO_SUBTYPE CPU_SUBTYPE_ARM64_ALL
#define ZOV_MACHO_ARM64 1
#define ZOV_MACHO_ALIGN 2u
#endif

typedef struct {
    uint32_t string_index;
    uint8_t type;
    uint8_t section;
    uint16_t description;
    uint64_t value;
} MachSymbol;

typedef struct {
    int32_t address;
    uint32_t symbol_index;
} MachRelocation;

static bool write_u32(FILE *stream, uint32_t value)
{
    uint8_t bytes[4] = {
        (uint8_t)value, (uint8_t)(value >> 8),
        (uint8_t)(value >> 16), (uint8_t)(value >> 24)
    };
    return fwrite(bytes, sizeof(bytes), 1, stream) == 1;
}

static bool write_u64(FILE *stream, uint64_t value)
{
    return write_u32(stream, (uint32_t)value) &&
           write_u32(stream, (uint32_t)(value >> 32));
}

static bool write_name(FILE *stream, const char *name)
{
    char field[16] = {0};
    size_t length = strlen(name);
    if (length >= sizeof(field))
        return false;
    memcpy(field, name, length);
    return fwrite(field, sizeof(field), 1, stream) == 1;
}

static char *macho_symbol_name(const char *name)
{
    size_t length = strlen(name);
    if (length > SIZE_MAX - 2)
        return NULL;
    char *symbol = malloc(length + 2);
    if (!symbol)
        return NULL;
    symbol[0] = '_';
    memcpy(symbol + 1, name, length + 1);
    return symbol;
}

static bool write_symbol(FILE *stream, const MachSymbol *symbol)
{
    uint8_t header[4] = {
        (uint8_t)symbol->type, symbol->section,
        (uint8_t)symbol->description, (uint8_t)(symbol->description >> 8)
    };
    return write_u32(stream, symbol->string_index) &&
           fwrite(header, sizeof(header), 1, stream) == 1 &&
           write_u64(stream, symbol->value);
}

static bool write_object(FILE *stream, const NirProgram *program,
                         uint8_t *text, size_t length,
                         const NirNativeFunction *layout,
                         const NirNativeRelocation *relocations,
                         size_t relocation_count)
{
    size_t function_count = program->function_count;
    if (length > UINT32_MAX || function_count >= UINT32_MAX ||
        relocation_count > UINT32_MAX / 8 || function_count > SIZE_MAX - relocation_count)
        return false;
    size_t allocated_symbols = function_count + relocation_count;
    if (allocated_symbols == 0)
        allocated_symbols = 1;
    if (allocated_symbols > UINT32_MAX ||
        allocated_symbols > SIZE_MAX / sizeof(MachSymbol))
        return false;

    const char **imports = relocation_count ? calloc(relocation_count, sizeof(*imports)) : NULL;
    MachRelocation *mrelocs = relocation_count ? calloc(relocation_count, sizeof(*mrelocs)) : NULL;
    MachSymbol *symbols = calloc(allocated_symbols, sizeof(*symbols));
    char **names = calloc(allocated_symbols, sizeof(*names));
    if ((relocation_count && (!imports || !mrelocs)) || !symbols || !names) {
        free(imports);
        free(mrelocs);
        free(symbols);
        free(names);
        return false;
    }

    size_t import_count = 0, locals = 0;
    for (size_t f = 0; f < function_count; ++f)
        if (!program->functions[f].exported &&
            strcmp(program->functions[f].name, "main") != 0)
            ++locals;
    for (size_t r = 0; r < relocation_count; ++r) {
        if (!relocations[r].symbol || !*relocations[r].symbol)
            goto failure;
        size_t i = 0;
        while (i < import_count && strcmp(imports[i], relocations[r].symbol) != 0)
            ++i;
        if (i == import_count)
            imports[import_count++] = relocations[r].symbol;
    }
    size_t symbol_count = function_count + import_count;
    if (symbol_count > UINT32_MAX)
        goto failure;

    size_t name_size = 1;
    size_t next_local = 0, next_global = locals;
    for (size_t f = 0; f < function_count; ++f) {
        const NirFunction *fn = &program->functions[f];
        bool external = fn->exported || strcmp(fn->name, "main") == 0;
        size_t index = external ? next_global++ : next_local++;
        names[index] = macho_symbol_name(fn->name);
        if (!names[index] || strlen(names[index]) + 1 > UINT32_MAX - name_size)
            goto failure;
        symbols[index] = (MachSymbol){
            .type = (uint8_t)(N_SECT | (external ? N_EXT : 0)),
            .section = 1,
            .value = layout[f].offset,
        };
        name_size += strlen(names[index]) + 1;
    }
    for (size_t i = 0; i < import_count; ++i) {
        size_t index = function_count + i;
        names[index] = macho_symbol_name(imports[i]);
        if (!names[index] || strlen(names[index]) + 1 > UINT32_MAX - name_size)
            goto failure;
        symbols[index].type = N_UNDF | N_EXT;
        name_size += strlen(names[index]) + 1;
    }
    uint32_t string_index = 1;
    for (size_t i = 0; i < symbol_count; ++i) {
        symbols[i].string_index = string_index;
        string_index += (uint32_t)strlen(names[i]) + 1;
    }

    for (size_t r = 0; r < relocation_count; ++r) {
        size_t i = 0;
        while (i < import_count && strcmp(imports[i], relocations[r].symbol) != 0)
            ++i;
        size_t relocation_width = ZOV_MACHO_ARM64 ? 4u : 4u;
        if (i == import_count || function_count + i >= (1u << 24) ||
            relocation_width > length ||
            relocations[r].offset > length - relocation_width ||
            relocations[r].offset > INT32_MAX - relocation_width)
            goto failure;
        mrelocs[r] = (MachRelocation){
            .address = (int32_t)relocations[r].offset,
            .symbol_index = (uint32_t)(function_count + i),
        };
        /* x86-64 Mach-O branch relocations are based at the end of the
         * 32-bit displacement field; keep the placeholder addend at zero. */
    }
    for (size_t i = 1; i < relocation_count; ++i) {
        MachRelocation item = mrelocs[i];
        size_t j = i;
        while (j > 0 && mrelocs[j - 1].address < item.address) {
            mrelocs[j] = mrelocs[j - 1];
            --j;
        }
        mrelocs[j] = item;
    }

    const uint32_t header_size = 32, segment_size = 152, symtab_size = 24;
    const uint32_t dysymtab_size = 80;
    const uint32_t command_size = segment_size + symtab_size + dysymtab_size;
    const uint32_t text_offset = header_size + command_size;
    if ((uint64_t)text_offset + length > UINT32_MAX)
        goto failure;
    uint32_t relocation_offset = relocation_count ? text_offset + (uint32_t)length : 0;
    uint64_t symbol_offset_64 = (uint64_t)text_offset + length + relocation_count * 8;
    uint64_t string_offset_64 = symbol_offset_64 + symbol_count * 16;
    if (symbol_offset_64 > UINT32_MAX || string_offset_64 > UINT32_MAX ||
        string_offset_64 + name_size > UINT32_MAX)
        goto failure;
    uint32_t symbol_offset = (uint32_t)symbol_offset_64;
    uint32_t string_offset = (uint32_t)string_offset_64;

    bool ok = write_u32(stream, MH_MAGIC_64) && write_u32(stream, ZOV_MACHO_CPU) &&
              write_u32(stream, ZOV_MACHO_SUBTYPE) && write_u32(stream, MH_OBJECT) &&
              write_u32(stream, 3) && write_u32(stream, command_size) &&
              write_u32(stream, 0) && write_u32(stream, 0);
    ok = ok && write_u32(stream, LC_SEGMENT_64) && write_u32(stream, segment_size) &&
         write_name(stream, "__TEXT") && write_u64(stream, 0) &&
         write_u64(stream, (uint64_t)text_offset + length) && write_u64(stream, 0) &&
         write_u64(stream, (uint64_t)text_offset + length) && write_u32(stream, 7) &&
         write_u32(stream, 7) && write_u32(stream, 1) && write_u32(stream, 0);
    ok = ok && write_name(stream, "__text") && write_name(stream, "__TEXT") &&
         write_u64(stream, 0) && write_u64(stream, length) &&
         write_u32(stream, text_offset) && write_u32(stream, ZOV_MACHO_ALIGN) &&
         write_u32(stream, relocation_offset) && write_u32(stream, (uint32_t)relocation_count) &&
         write_u32(stream, S_ATTR_PURE_INSTRUCTIONS | S_ATTR_SOME_INSTRUCTIONS) &&
         write_u32(stream, 0) && write_u32(stream, 0) && write_u32(stream, 0);
    ok = ok && write_u32(stream, LC_SYMTAB) && write_u32(stream, symtab_size) &&
         write_u32(stream, symbol_offset) && write_u32(stream, (uint32_t)symbol_count) &&
         write_u32(stream, string_offset) && write_u32(stream, (uint32_t)name_size);
    ok = ok && write_u32(stream, LC_DYSYMTAB) && write_u32(stream, dysymtab_size) &&
         write_u32(stream, 0) && write_u32(stream, (uint32_t)locals) &&
         write_u32(stream, (uint32_t)locals) &&
         write_u32(stream, (uint32_t)(function_count - locals)) &&
         write_u32(stream, (uint32_t)function_count) &&
         write_u32(stream, (uint32_t)import_count) &&
         write_u32(stream, 0) && write_u32(stream, 0) &&
         write_u32(stream, 0) && write_u32(stream, 0) &&
         write_u32(stream, 0) && write_u32(stream, 0) &&
         write_u32(stream, 0) && write_u32(stream, 0) &&
         write_u32(stream, 0) && write_u32(stream, 0) &&
         write_u32(stream, 0) && write_u32(stream, 0);
    ok = ok && fwrite(text, 1, length, stream) == length;
    for (size_t i = 0; ok && i < relocation_count; ++i) {
        uint32_t info = mrelocs[i].symbol_index | (1u << 24) | (2u << 25) |
                        (1u << 27) | (MACHO_RELOC_BRANCH << 28);
        ok = write_u32(stream, (uint32_t)mrelocs[i].address) && write_u32(stream, info);
    }
    for (size_t i = 0; ok && i < symbol_count; ++i)
        ok = write_symbol(stream, &symbols[i]);
    ok = ok && fputc(0, stream) != EOF;
    for (size_t i = 0; ok && i < symbol_count; ++i) {
        size_t size = strlen(names[i]) + 1;
        ok = fwrite(names[i], 1, size, stream) == size;
    }
    for (size_t i = 0; i < symbol_count; ++i)
        free(names[i]);
    free(imports);
    free(mrelocs);
    free(symbols);
    free(names);
    return ok;

failure:
    for (size_t i = 0; i < allocated_symbols; ++i)
        free(names[i]);
    free(imports);
    free(mrelocs);
    free(symbols);
    free(names);
    return false;
}

static bool link_object(const char *object, const char *output)
{
    const char *cc = zov_cc();
    pid_t child = fork();
    if (child == 0) {
        execlp(cc, cc, "-o", output, object, (char *)NULL);
        perror(cc);
        _exit(127);
    }
    if (child < 0) {
        perror("zovc: cannot start native linker");
        return false;
    }
    int status;
    pid_t result;
    do {
        result = waitpid(child, &status, 0);
    } while (result < 0 && errno == EINTR);
    return result == child && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

bool native_macho_supported(void)
{
    return true;
}

int native_macho_compile(const Program *program, const char *output, bool object_only,
                         NirOptLevel opt_level, bool debug_info)
{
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
    NirNativeFunction *layout = NULL;
    NirNativeRelocation *relocations = NULL;
    NirError emit_error;
    bool emitted;
#if ZOV_MACHO_ARM64
    emitted = nir_aarch64_emit_program_with_relocations(
        &ir, &bytes, &length, &layout, &relocations, &relocation_count,
        &emit_error);
#else
    emitted = nir_x86_emit_program_with_relocations(
        &ir, &bytes, &length, &layout, &relocations, &relocation_count,
        &emit_error);
#endif
    if (!emitted) {
        fprintf(stderr, "zovc: native backend: %s\n", emit_error.message);
        goto cleanup;
    }

    const char *stem = object_only ? output : zov_tmp_dir();
    const char *suffix = object_only ? ".XXXXXX" : "/zov-native.XXXXXX";
    size_t capacity = strlen(stem) + strlen(suffix) + 1;
    char *temporary = malloc(capacity);
    if (!temporary) {
        fprintf(stderr, "zovc: native backend: out of memory creating object\n");
        goto cleanup;
    }
    snprintf(temporary, capacity, "%s%s", stem, suffix);
    int fd = mkstemp(temporary);
    if (fd < 0) {
        perror(temporary);
        free(temporary);
        goto cleanup;
    }
    bool ok;
    if (debug_info) {
        close(fd);
        ok = native_debug_assemble_object(&ir, bytes, length, layout,
                                          relocations, relocation_count,
                                          temporary);
    } else {
        FILE *stream = fdopen(fd, "wb");
        if (!stream) {
            perror(temporary);
            close(fd);
            unlink(temporary);
            free(temporary);
            goto cleanup;
        }
        ok = write_object(stream, &ir, bytes, length, layout,
                          relocations, relocation_count);
        if (fclose(stream) != 0)
            ok = false;
    }
    if (!ok) {
        fprintf(stderr, "zovc: native backend: could not write Mach-O object\n");
        unlink(temporary);
    } else if (object_only) {
        if (rename(temporary, output) == 0)
            rc = 0;
        else {
            perror(output);
            unlink(temporary);
        }
    } else {
        if (link_object(temporary, output))
            rc = 0;
        else {
            fprintf(stderr, "zovc: native backend: linking failed\n");
            unlink(temporary);
        }
    }
    free(temporary);

cleanup:
    free(relocations);
    free(layout);
    free(bytes);
    nir_lower_free(&ir);
    return rc;
}

#else

bool native_macho_supported(void)
{
    return false;
}

int native_macho_compile(const Program *program, const char *output, bool object_only,
                         NirOptLevel opt_level, bool debug_info)
{
    (void)program;
    (void)output;
    (void)object_only;
    (void)opt_level;
    (void)debug_info;
    return 1;
}

#endif
