# Optional native package manager inventory; tools/compiler-build.sh supplies
# this list only when native package support is enabled.
ZOV_PACKAGE_NATIVE_OBJS = pkg/cli.o pkg/git.o pkg/download.o pkg/integrity.o \
       pkg/archive.o pkg/gzip.o pkg/tar_parse.o pkg/admin.o pkg/toolchain.o \
       pkg/init_add.o pkg/project_cli.o pkg/build_run_cli.o
ZOV_PACKAGE_NATIVE_HEADERS = include/analysis.h include/ast.h include/borrow.h \
       include/codegen.h include/common.h include/diag.h include/driver.h \
       include/frontend.h include/modules.h include/native_aarch64.h \
       include/native_coff.h include/native_debug.h include/native_elf.h \
       include/native_ir.h include/native_lower.h include/native_macho.h \
       include/native_x86.h include/parser.h include/platform.h include/sema.h \
       include/token.h include/zov_version.h pkg/pkg.h pkg/init.h \
       pkg/archive.h pkg/gzip.h pkg/tar_internal.h pkg/admin.h pkg/init_add.h \
       pkg/project_cli.h pkg/build_run_cli.h pkg/cli.h pkg/git.h lib/std/zov_compat.h \
       pkg/download.h pkg/integrity.h
