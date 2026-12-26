.POSIX:

CC = cc
CFLAGS = -std=c99 -Wall -Wextra -Werror -pedantic -O2 -Iinclude
LDLIBS = -lm
# Inventory files establish module ownership while keeping source and public
# include paths stable. The bootstrap and compiler share these objects.
include tools/modules/frontend.mk
include tools/modules/semantic.mk
include tools/modules/analysis.mk
include tools/modules/backend.mk
include tools/modules/driver.mk
include tools/modules/package-core.mk
include tools/modules/package-native.mk
CORE = $(ZOV_FRONTEND_OBJS) $(ZOV_SEMANTIC_OBJS) $(ZOV_ANALYSIS_OBJS) \
       $(ZOV_BACKEND_OBJS) $(ZOV_DRIVER_OBJS) $(ZOV_PACKAGE_CORE_OBJS)
HEADERS = $(ZOV_FRONTEND_HEADERS) $(ZOV_SEMANTIC_HEADERS) \
       $(ZOV_ANALYSIS_HEADERS) $(ZOV_BACKEND_HEADERS) $(ZOV_DRIVER_HEADERS) \
       $(ZOV_PACKAGE_CORE_HEADERS) $(ZOV_PACKAGE_NATIVE_HEADERS) $(ZOV_ENTRY_HEADERS)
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

NATIVE_PKG_OBJS = $(ZOV_PACKAGE_NATIVE_OBJS)
NATIVE_PKG_CFLAGS =
NATIVE_PKG_LIBS =
NATIVE_LICENSEDIR = $(PREFIX)/share/licenses/zov/native-pkg

zov$(EXEEXT): $(OBJ) $(NATIVE_PKG_OBJS)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(OBJ) $(NATIVE_PKG_OBJS) $(TCC_LIBS) $(LDLIBS) $(NATIVE_PKG_LIBS)

zovc$(EXEEXT): zov$(EXEEXT)
	@if [ -n "$(EXEEXT)" ]; then cp -f "zov$(EXEEXT)" "$@"; \
	else ln -sf zov "$@"; fi

.SUFFIXES:
.SUFFIXES: .c .o
.c.o:
	$(CC) $(CPPFLAGS) $(CFLAGS) $(TCC_CFLAGS) -c -o $@ $<

$(OBJ): $(TCC_DEP) build/compiler-profile
$(ZOV_FRONTEND_OBJS): $(ZOV_FRONTEND_HEADERS)
$(ZOV_SEMANTIC_OBJS): $(ZOV_SEMANTIC_HEADERS)
$(ZOV_ANALYSIS_OBJS): $(ZOV_ANALYSIS_HEADERS)
$(ZOV_BACKEND_OBJS): $(ZOV_BACKEND_HEADERS)
$(ZOV_DRIVER_OBJS): $(ZOV_DRIVER_HEADERS)
$(ZOV_PACKAGE_CORE_OBJS): $(ZOV_PACKAGE_CORE_HEADERS)
$(NATIVE_PKG_OBJS): $(ZOV_PACKAGE_NATIVE_HEADERS)

pkg/init.o: pkg/init.c lib/std/zov_compat.h

src/main.o: src/main.c $(ZOV_ENTRY_HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(TCC_CFLAGS) -c -o $@ src/main.c

$(NATIVE_PKG_OBJS): pkg/cli.h pkg/git.h pkg/download.h pkg/integrity.h \
       pkg/archive.h pkg/gzip.h pkg/tar_internal.h pkg/admin.h pkg/init_add.h \
       pkg/project_cli.h pkg/build_run_cli.h build/compiler-profile

pkg/git.o: pkg/git.c
	$(CC) $(CPPFLAGS) $(CFLAGS) $(NATIVE_PKG_CFLAGS) -c -o $@ pkg/git.c

pkg/download.o: pkg/download.c lib/std/zov_compat.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(NATIVE_PKG_CFLAGS) -c -o $@ pkg/download.c

pkg/archive.o: pkg/archive.c pkg/archive.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ pkg/archive.c

pkg/gzip.o: pkg/gzip.c pkg/gzip.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ pkg/gzip.c

pkg/tar_parse.o: pkg/tar_parse.c pkg/tar_internal.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ pkg/tar_parse.c

pkg/admin.o: pkg/admin.c pkg/admin.h $(ZOV_PACKAGE_NATIVE_HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(NATIVE_PKG_CFLAGS) -c -o $@ pkg/admin.c

pkg/toolchain.o: pkg/toolchain.c pkg/admin.h pkg/archive.h pkg/download.h pkg/integrity.h $(ZOV_PACKAGE_NATIVE_HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(NATIVE_PKG_CFLAGS) -c -o $@ pkg/toolchain.c

pkg/init_add.o: pkg/init_add.c pkg/init_add.h $(ZOV_PACKAGE_NATIVE_HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ pkg/init_add.c

pkg/project_cli.o: pkg/project_cli.c pkg/project_cli.h $(ZOV_PACKAGE_NATIVE_HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ pkg/project_cli.c

pkg/build_run_cli.o: pkg/build_run_cli.c pkg/build_run_cli.h $(ZOV_PACKAGE_NATIVE_HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ pkg/build_run_cli.c

build/compiler-profile: FORCE
	@mkdir -p build
	@printf '%s\n' '$(HOST_PROFILE)' > "$@.tmp"
	@if cmp -s "$@.tmp" "$@"; then rm -f "$@.tmp"; else mv "$@.tmp" "$@"; fi

src/main-bootstrap.o: src/main.c $(HEADERS) $(TCC_DEP) build/compiler-profile
	$(CC) $(CPPFLAGS) $(CFLAGS) $(TCC_CFLAGS) -DZOV_BOOTSTRAP -c -o $@ src/main.c

zovc-bootstrap$(EXEEXT): $(CORE) src/main-bootstrap.o
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(CORE) src/main-bootstrap.o $(TCC_LIBS) $(LDLIBS)

.tcc-built:
	sh tools/build-tinycc.sh "$(VENDOR_MAKE)" "$(TCC_DIR)"
	touch $@

build/frontend-api-test$(EXEEXT): tests/frontend_api.c src/frontend.c src/lexer.c src/ast.c src/diag.c $(ZOV_FRONTEND_HEADERS)
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ tests/frontend_api.c src/frontend.c src/lexer.c src/ast.c src/diag.c -lm

test-frontend-api: build/frontend-api-test$(EXEEXT) FORCE
	./build/frontend-api-test$(EXEEXT)

build/analysis-api-test$(EXEEXT): tests/analysis_api.c src/analysis.c src/ast.c src/diag.c $(ZOV_ANALYSIS_HEADERS) $(ZOV_FRONTEND_HEADERS)
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ tests/analysis_api.c src/analysis.c src/ast.c src/diag.c -lm

test-analysis-api: build/analysis-api-test$(EXEEXT) FORCE
	./build/analysis-api-test$(EXEEXT)

# Test the host adapters directly. The root Makefile also exercises the CLI
# using the development compiler.
test-pkg-native: FORCE
	sh tests/pkg_native_adapters.sh
	sh tests/pkg_archive.sh
	CC="$(CC)" sh tests/pkg_native_commands.sh

test-module-inventory: FORCE
	python3 tools/check-build-modules.py
	sh tests/check-module-rebuilds.sh "$(MAKE)" "$(HOST_PROFILE)" "$(CC)" "$(CFLAGS)" "$(CPPFLAGS)"

install: FORCE
	sh tools/compiler-package.sh install "$(EXEEXT)" "$(PACKAGE_OS)" "$(BINDIR)" "$(STDLIBDIR)" \
	    "$(RUNTIMEDIR)" "$(TCCRUNTIMEDIR)" "$(TCC_DEP)" "$(NATIVE_LICENSEDIR)"

dist: FORCE
	sh tools/compiler-package.sh dist "$(EXEEXT)" "$(PACKAGE_OS)" "$(DISTDIR)" "$(PLATFORM_TARGET)" "$(TCC_DEP)"

clean: FORCE
	rm -rf zov zov.exe zovc zovc.exe zovc-bootstrap zovc-bootstrap.exe sklad \
	    build $(OBJ) pkg/cli.o pkg/git.o pkg/download.o pkg/integrity.o pkg/archive.o pkg/gzip.o pkg/tar_parse.o pkg/admin.o pkg/toolchain.o pkg/init_add.o pkg/project_cli.o pkg/build_run_cli.o src/main-bootstrap.o .zov-test-bin "$(DISTDIR)" .tcc-built

FORCE:
