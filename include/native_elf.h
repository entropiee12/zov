/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZOV_NATIVE_ELF_H
#define ZOV_NATIVE_ELF_H

#include "ast.h"
#include "native_ir.h"
#include <stdbool.h>

bool native_elf_supported(void);
int native_elf_compile(const Program *program, const char *output, bool object_only,
                       NirOptLevel opt_level, bool debug_info);

#endif
