/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "native_elf.h"

#if defined(__linux__) && !defined(__ILP32__) && \
    (defined(__x86_64__) || defined(__aarch64__))
#include "native_lower.h"
#include "native_debug.h"
#include "native_x86.h"
#include "native_aarch64.h"
#include "platform.h"

#include <elf.h>
#include <errno.h>
#include <sys/wait.h>
#include <unistd.h>

#if defined(__x86_64__)
#define ZOV_ELF_MACHINE EM_X86_64
#define ZOV_ELF_CALL_RELOC R_X86_64_PLT32
#define ZOV_ELF_CALL_ADDEND (-4)
#else
#define ZOV_ELF_MACHINE EM_AARCH64
#define ZOV_ELF_CALL_RELOC R_AARCH64_CALL26
#define ZOV_ELF_CALL_ADDEND 0
#endif

enum {
    SEC_NULL, SEC_TEXT, SEC_RELA_TEXT, SEC_SYMBOLS, SEC_STRINGS,
    SEC_NAMES, SEC_STACK, SEC_COUNT
};

static bool write_object(FILE *stream, const NirProgram *program,
                         const uint8_t *text, size_t length,
                         const NirNativeFunction *layout,
                         const NirNativeRelocation *relocations,
                         size_t relocation_count)
{
    static const char names[] =
        "\0.text\0.rela.text\0.symtab\0.strtab\0.shstrtab\0.note.GNU-stack";
    const size_t count = program->function_count;
    if (count >= UINT32_MAX || relocation_count > SIZE_MAX / sizeof(Elf64_Rela))
        return false;
    const char **imports = relocation_count
                               ? calloc(relocation_count, sizeof(*imports))
                               : NULL;
    size_t import_count = 0, string_size = 1, locals = 1;
    if (relocation_count && !imports)
        return false;
    for (size_t f = 0; f < count; ++f) {
        const NirFunction *fn = &program->functions[f];
        size_t size = strlen(fn->name) + 1;
        if (size > UINT32_MAX - string_size) {
            free(imports);
            return false;
        }
        string_size += size;
        if (!fn->exported && strcmp(fn->name, "main") != 0)
            ++locals;
    }
    for (size_t r = 0; r < relocation_count; ++r) {
        if (!relocations[r].symbol || !*relocations[r].symbol) {
            free(imports);
            return false;
        }
        size_t i = 0;
        while (i < import_count && strcmp(imports[i], relocations[r].symbol) != 0)
            ++i;
        if (i == import_count) {
            size_t size = strlen(relocations[r].symbol) + 1;
            if (size > UINT32_MAX - string_size) {
                free(imports);
                return false;
            }
            string_size += size;
            imports[import_count++] = relocations[r].symbol;
        }
    }
    if (import_count >= UINT32_MAX ||
        count > UINT32_MAX - import_count - 1 ||
        count + import_count + 1 > SIZE_MAX / sizeof(Elf64_Sym)) {
        free(imports);
        return false;
    }
    size_t symbol_count = count + import_count + 1;
    Elf64_Sym *symbols = calloc(symbol_count, sizeof(*symbols));
    Elf64_Rela *rela = relocation_count
                           ? calloc(relocation_count, sizeof(*rela))
                           : NULL;
    if (!symbols || (relocation_count && !rela)) {
        free(imports);
        free(symbols);
        free(rela);
        return false;
    }

    /* Linux x86-64 uses little-endian ELF64 and the layouts in elf.h. */
    Elf64_Ehdr head = {
        .e_ident = {ELFMAG0, ELFMAG1, ELFMAG2, ELFMAG3, ELFCLASS64, ELFDATA2LSB, EV_CURRENT},
        .e_type = ET_REL, .e_machine = ZOV_ELF_MACHINE, .e_version = EV_CURRENT,
        .e_ehsize = sizeof(head), .e_shentsize = sizeof(Elf64_Shdr),
        .e_shnum = SEC_COUNT, .e_shstrndx = SEC_NAMES,
    };
    Elf64_Shdr sections[SEC_COUNT] = {0};
    sections[SEC_TEXT] = (Elf64_Shdr){
        .sh_name = 1, .sh_type = SHT_PROGBITS, .sh_flags = SHF_ALLOC | SHF_EXECINSTR,
        .sh_offset = sizeof(head), .sh_size = length, .sh_addralign = 16,
    };
    uint64_t text_end = sizeof(head) + (uint64_t)length;
    uint64_t rela_offset = (text_end + 7) & ~UINT64_C(7);
    sections[SEC_RELA_TEXT] = (Elf64_Shdr){
        .sh_name = 7, .sh_type = SHT_RELA, .sh_offset = rela_offset,
        .sh_size = relocation_count * sizeof(*rela), .sh_addralign = 8,
        .sh_entsize = sizeof(*rela), .sh_link = SEC_SYMBOLS,
        .sh_info = SEC_TEXT,
    };
    uint64_t rela_end = rela_offset + sections[SEC_RELA_TEXT].sh_size;
    sections[SEC_SYMBOLS] = (Elf64_Shdr){
        .sh_name = 18, .sh_type = SHT_SYMTAB,
        .sh_offset = (rela_end + 7) & ~UINT64_C(7),
        .sh_size = symbol_count * sizeof(*symbols), .sh_addralign = 8,
        .sh_entsize = sizeof(*symbols), .sh_link = SEC_STRINGS,
        .sh_info = (Elf64_Word)locals,
    };
    uint64_t symbols_end = sections[SEC_SYMBOLS].sh_offset +
                           sections[SEC_SYMBOLS].sh_size;
    sections[SEC_STRINGS] = (Elf64_Shdr){
        .sh_name = 26, .sh_type = SHT_STRTAB, .sh_offset = symbols_end,
        .sh_size = string_size, .sh_addralign = 1,
    };
    sections[SEC_NAMES] = (Elf64_Shdr){
        .sh_name = 34, .sh_type = SHT_STRTAB,
        .sh_offset = sections[SEC_STRINGS].sh_offset + string_size,
        .sh_size = sizeof(names), .sh_addralign = 1,
    };
    uint64_t names_end = sections[SEC_NAMES].sh_offset + sizeof(names);
    sections[SEC_STACK] = (Elf64_Shdr){
        .sh_name = 44, .sh_type = SHT_PROGBITS, .sh_offset = names_end,
        .sh_addralign = 1,
    };
    head.e_shoff = (names_end + 7) & ~UINT64_C(7);

    size_t local = 1, global = locals, name_offset = 1;
    for (size_t f = 0; f < count; ++f) {
        const NirFunction *fn = &program->functions[f];
        bool exported = fn->exported || strcmp(fn->name, "main") == 0;
        symbols[exported ? global++ : local++] = (Elf64_Sym){
            .st_name = (Elf64_Word)name_offset,
            .st_info = ELF64_ST_INFO(exported ? STB_GLOBAL : STB_LOCAL, STT_FUNC),
            .st_shndx = SEC_TEXT, .st_value = layout[f].offset, .st_size = layout[f].length,
        };
        name_offset += strlen(fn->name) + 1;
    }
    for (size_t i = 0; i < import_count; ++i) {
        size_t size = strlen(imports[i]) + 1;
        symbols[count + 1 + i] = (Elf64_Sym){
            .st_name = (Elf64_Word)name_offset,
            .st_info = ELF64_ST_INFO(STB_GLOBAL, STT_FUNC),
            .st_shndx = SHN_UNDEF,
        };
        name_offset += size;
    }
    for (size_t r = 0; r < relocation_count; ++r) {
        size_t i = 0;
        while (i < import_count && strcmp(imports[i], relocations[r].symbol) != 0)
            ++i;
        if (i == import_count) {
            free(imports);
            free(symbols);
            free(rela);
            return false;
        }
        rela[r] = (Elf64_Rela){
            .r_offset = relocations[r].offset,
            .r_info = ELF64_R_INFO(count + 1 + i, ZOV_ELF_CALL_RELOC),
            .r_addend = ZOV_ELF_CALL_ADDEND,
        };
    }

    uint8_t padding[8] = {0};
    size_t rela_padding = (size_t)(rela_offset - text_end);
    size_t symbols_padding = (size_t)(sections[SEC_SYMBOLS].sh_offset - rela_end);
    size_t names_padding = (size_t)(head.e_shoff - names_end);
    bool ok = fwrite(&head, sizeof(head), 1, stream) == 1 &&
              fwrite(text, 1, length, stream) == length &&
              fwrite(padding, 1, rela_padding, stream) == rela_padding;
    if (ok && relocation_count)
        ok = fwrite(rela, sizeof(*rela), relocation_count, stream) == relocation_count;
    ok = ok && fwrite(padding, 1, symbols_padding, stream) == symbols_padding &&
         fwrite(symbols, sizeof(*symbols), symbol_count, stream) == symbol_count &&
         fputc(0, stream) != EOF;
    for (size_t f = 0; ok && f < count; ++f) {
        const char *name = program->functions[f].name;
        size_t size = strlen(name) + 1;
        ok = fwrite(name, 1, size, stream) == size;
    }
    for (size_t i = 0; ok && i < import_count; ++i) {
        size_t size = strlen(imports[i]) + 1;
        ok = fwrite(imports[i], 1, size, stream) == size;
    }
    free(imports);
    free(symbols);
    free(rela);
    return ok && fwrite(names, sizeof(names), 1, stream) == 1 &&
           fwrite(padding, 1, names_padding, stream) == names_padding &&
           fwrite(sections, sizeof(sections), 1, stream) == 1;
}

static bool link_object(const char *object, const char *output)
{
    const char *cc = zov_cc();
    pid_t child = fork();
    if (child == 0) {
#if defined(__x86_64__)
        execlp(cc, cc, "-no-pie", "-o", output, object, (char *)NULL);
#else
        execlp(cc, cc, "-o", output, object, (char *)NULL);
#endif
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

bool native_elf_supported(void)
{
    return true;
}

int native_elf_compile(const Program *program, const char *output, bool object_only,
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
    uint8_t *bytes;
    size_t length;
    NirNativeFunction *layout;
    NirNativeRelocation *relocations;
    size_t relocation_count;
    NirError emit_error;
#if defined(__x86_64__)
    if (!nir_x86_emit_program_with_relocations(
            &ir, &bytes, &length, &layout, &relocations,
            &relocation_count, &emit_error)) {
#else
    if (!nir_aarch64_emit_program_with_relocations(
            &ir, &bytes, &length, &layout, &relocations,
            &relocation_count, &emit_error)) {
#endif
        fprintf(stderr, "zovc: native backend: %s\n", emit_error.message);
        goto free_ir;
    }

    const char *stem = object_only ? output : zov_tmp_dir();
    const char *suffix = object_only ? ".XXXXXX" : "/zov-native.XXXXXX";
    size_t capacity = strlen(stem) + strlen(suffix) + 1;
    char *temporary = malloc(capacity);
    if (!temporary) {
        fprintf(stderr, "zovc: native backend: out of memory creating object\n");
        goto free_image;
    }
    snprintf(temporary, capacity, "%s%s", stem, suffix);
    int fd = mkstemp(temporary);
    if (fd < 0) {
        perror(temporary);
        goto free_path;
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
            goto remove_object;
        }
        ok = write_object(stream, &ir, bytes, length, layout,
                          relocations, relocation_count);
        if (fclose(stream) != 0)
            ok = false;
    }
    if (!ok) {
        fprintf(stderr, "zovc: native backend: could not write ELF object\n");
        goto remove_object;
    }
    if (object_only) {
        if (rename(temporary, output) == 0) {
            rc = 0;
            goto free_path;
        }
        perror(output);
    } else if (link_object(temporary, output)) {
        rc = 0;
    } else {
        fprintf(stderr, "zovc: native backend: linking failed\n");
    }

remove_object:
    unlink(temporary);
free_path:
    free(temporary);
free_image:
    free(relocations);
    free(layout);
    free(bytes);
free_ir:
    nir_lower_free(&ir);
    return rc;
}

#else

bool native_elf_supported(void)
{
    return false;
}

int native_elf_compile(const Program *program, const char *output, bool object_only,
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
