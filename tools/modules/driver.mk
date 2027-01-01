# Compiler driver orchestration inventory.
ZOV_DRIVER_OBJS = src/driver.o
ZOV_DRIVER_HEADERS = include/analysis.h include/ast.h include/borrow.h \
       include/codegen.h include/common.h include/diag.h include/driver.h \
       include/frontend.h include/native_ir.h include/native_lower.h \
       include/parser.h include/platform.h include/sema.h include/token.h
ZOV_ENTRY_HEADERS = include/common.h include/driver.h pkg/cli.h include/zov_version.h
