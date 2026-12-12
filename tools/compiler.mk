.POSIX:

CC = cc
CFLAGS = -std=c99 -Wall -Wextra -Werror -pedantic -O2 -Iinclude
LDLIBS = -lm
# Headers are inexpensive to track as one inventory. The bootstrap and compiler
# share objects and differ only in the entry point and generated package code.
CORE = src/lexer.o src/ast.o src/parser.o src/cimport.o src/modules.o \
       pkg/manifest.o pkg/lock.o pkg/resolver.o src/sema.o src/borrow.o src/codegen.o src/driver.o \
       src/diag.o src/frontend.o src/analysis.o src/syntax_cli.o src/native_ir.o \
       src/native_opt.o src/native_lower.o src/platform.o src/native_x86.o \
       src/native_aarch64.o src/native_debug.o src/native_elf.o \
       src/native_macho.o src/native_coff.o
HEADERS = include/ast.h include/borrow.h include/cimport.h \
       include/codegen.h include/common.h include/diag.h \
       include/driver.h include/frontend.h include/analysis.h include/modules.h \
       include/native_aarch64.h include/native_coff.h \
       include/native_debug.h include/native_elf.h include/native_ir.h \
       include/native_lower.h include/native_macho.h \
       include/native_x86.h include/parser.h pkg/pkg.h \
       include/platform.h include/sema.h include/token.h \
       include/zov_version.h
STD = lib/std/arena.zov lib/std/env.zov lib/std/fs.zov lib/std/io.zov \
       lib/std/map.zov lib/std/math.zov lib/std/mem.zov lib/std/proc.zov \
       lib/std/str.zov lib/std/strsplit.zov lib/std/time.zov \
       lib/std/vec.zov
OBJ = $(CORE) src/main.o
TCC_DIR = vendor/tinycc
PREFIX = /usr/local
BINDIR = $(PREFIX)/bin
LIBDIR = $(PREFIX)/lib
INCDIR = $(PREFIX)/include
STDLIBDIR = $(LIBDIR)/std
RUNTIMEDIR = $(INCDIR)/runtime
TCCRUNTIMEDIR = $(LIBDIR)/zov/tinycc
DISTDIR = dist

zov$(EXEEXT): $(OBJ) build/pkg.o
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(OBJ) build/pkg.o $(TCC_LIBS) $(LDLIBS)

zovc$(EXEEXT): zov$(EXEEXT)
	@if [ -n "$(EXEEXT)" ]; then cp -f "zov$(EXEEXT)" "$@"; \
	else ln -sf zov "$@"; fi

.SUFFIXES:
.SUFFIXES: .c .o
.c.o:
	$(CC) $(CPPFLAGS) $(CFLAGS) $(TCC_CFLAGS) -c -o $@ $<

$(OBJ): $(HEADERS) $(TCC_DEP) build/compiler-profile

build/compiler-profile: FORCE
	@mkdir -p build
	@printf '%s\n' '$(HOST_PROFILE)' > "$@.tmp"
	@if cmp -s "$@.tmp" "$@"; then rm -f "$@.tmp"; else mv "$@.tmp" "$@"; fi

src/main-bootstrap.o: src/main.c $(HEADERS) $(TCC_DEP) build/compiler-profile
	$(CC) $(CPPFLAGS) $(CFLAGS) $(TCC_CFLAGS) -DZOV_BOOTSTRAP -c -o $@ src/main.c

zovc-bootstrap$(EXEEXT): $(CORE) src/main-bootstrap.o
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(CORE) src/main-bootstrap.o $(TCC_LIBS) $(LDLIBS)

build/pkg.c: zovc-bootstrap$(EXEEXT) tools/pkg/main.zov $(STD)
	@mkdir -p build
	./zovc-bootstrap$(EXEEXT) --emit-c tools/pkg/main.zov > $@.tmp
	mv $@.tmp $@

build/pkg.o: build/pkg.c
	$(CC) $(CPPFLAGS) -std=c99 -w -Dmain=zov_pkg_main -Ilib/std -c -o $@ build/pkg.c

.tcc-built:
	sh tools/build-tinycc.sh "$(VENDOR_MAKE)" "$(TCC_DIR)"
	touch $@

build/frontend-api-test$(EXEEXT): tests/frontend_api.c src/frontend.c src/lexer.c src/ast.c src/diag.c $(HEADERS)
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ tests/frontend_api.c src/frontend.c src/lexer.c src/ast.c src/diag.c -lm

test-frontend-api: build/frontend-api-test$(EXEEXT) FORCE
	./build/frontend-api-test$(EXEEXT)

build/analysis-api-test$(EXEEXT): tests/analysis_api.c src/analysis.c src/ast.c src/diag.c $(HEADERS)
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ tests/analysis_api.c src/analysis.c src/ast.c src/diag.c -lm

test-analysis-api: build/analysis-api-test$(EXEEXT) FORCE
	./build/analysis-api-test$(EXEEXT)

# The native package adapters are intentionally tested as host modules rather
# than linked into the bootstrap compiler or release binary in this slice.
test-pkg-native: FORCE
	sh tests/pkg_native_adapters.sh

install: FORCE
	sh tools/compiler-package.sh install "$(EXEEXT)" "$(BINDIR)" "$(STDLIBDIR)" \
	    "$(RUNTIMEDIR)" "$(TCCRUNTIMEDIR)" "$(TCC_DEP)"

dist: FORCE
	sh tools/compiler-package.sh dist "$(EXEEXT)" "$(DISTDIR)" "$(PLATFORM_TARGET)" "$(TCC_DEP)"

clean: FORCE
	rm -rf zov zov.exe zovc zovc.exe zovc-bootstrap zovc-bootstrap.exe sklad \
	    build $(OBJ) src/main-bootstrap.o .zov-test-bin "$(DISTDIR)" .tcc-built

FORCE:
