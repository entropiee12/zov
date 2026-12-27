# Frontend and syntax protocol compilation inventory.
ZOV_FRONTEND_OBJS = src/lexer.o src/ast.o src/parser.o src/cimport.o \
       src/modules.o src/diag.o src/frontend.o src/syntax_cli.o
ZOV_FRONTEND_HEADERS = include/ast.h include/cimport.h include/common.h \
       include/diag.h include/frontend.h include/modules.h include/parser.h \
       include/platform.h \
       include/token.h pkg/pkg.h
