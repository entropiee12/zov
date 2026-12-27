# C99 and native code generation compilation inventory.
ZOV_BACKEND_OBJS = src/codegen.o src/native_ir.o src/native_opt.o \
       src/native_lower.o src/platform.o src/native_x86.o \
       src/native_aarch64.o src/native_debug.o src/native_elf.o \
       src/native_macho.o src/native_coff.o
ZOV_BACKEND_HEADERS = include/ast.h include/codegen.h include/common.h \
       include/diag.h include/native_aarch64.h include/native_coff.h \
       include/native_debug.h include/native_elf.h \
       include/native_ir.h include/native_lower.h include/native_macho.h \
       include/native_x86.h include/platform.h include/sema.h include/token.h \
       lib/std/zov_compat.h
