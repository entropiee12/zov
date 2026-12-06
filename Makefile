CC      ?= cc
CFLAGS   = -std=c99 -Wall -Wextra -Werror -pedantic -O2 -Iinclude
SRC      = src/lexer.c src/ast.c src/parser.c src/cimport.c src/modules.c src/pkg.c src/sema.c src/borrow.c src/codegen.c src/driver.c src/main.c src/diag.c src/frontend.c src/syntax_cli.c src/native_ir.c src/native_opt.c src/native_lower.c src/platform.c src/native_x86.c src/native_aarch64.c src/native_debug.c src/native_elf.c src/native_macho.c src/native_coff.c
OBJ      = $(SRC:.c=.o)
# This Makefile requires GNU make.  BSD builds additionally need the
# coreutils package (sha256sum is used by the test suite).
UNAME_S ?= $(shell uname -s)
UNAME_M ?= $(shell uname -m)

ifeq ($(OS),Windows_NT)
  USE_LIBTCC ?= 0
  EXEEXT = .exe
else
  EXEEXT =
  ifeq ($(UNAME_S),Darwin)
    USE_LIBTCC ?= 0
  else
    USE_LIBTCC ?= 1
  endif
endif
ZOV_EXE = zov$(EXEEXT)

PREFIX   ?= /usr/local
BINDIR   ?= $(PREFIX)/bin
LIBDIR   ?= $(PREFIX)/lib
INCDIR   ?= $(PREFIX)/include
STDLIBDIR = $(LIBDIR)/std
RUNTIMEDIR = $(INCDIR)/runtime
TCCRUNTIMEDIR = $(LIBDIR)/zov/tinycc

TCC_DIR   = vendor/tinycc
TCC_STAMP = .tcc-built
TCC_LIB   = $(TCC_DIR)/libtcc.a

LDLIBS   += -lm
ifeq ($(USE_LIBTCC),1)
TCC_DEP   = $(TCC_STAMP)
LDLIBS   += $(TCC_LIB) -lpthread
# dlopen lives in libc on the BSDs (there is no libdl to link).
ifeq ($(UNAME_S),Linux)
LDLIBS   += -ldl
endif
CFLAGS   += -DUSE_LIBTCC -I$(TCC_DIR)
else
TCC_DEP   =
endif

all: zov zovc

# The compiler name is an alias of the unified executable.
zovc: zov
ifeq ($(OS),Windows_NT)
	cp -f $(ZOV_EXE) zovc$(EXEEXT)
else
	ln -sf zov $@
endif

build/pkg.c: zovc-bootstrap tools/pkg/main.zov $(wildcard lib/std/*.zov)
	@mkdir -p build
	./zovc-bootstrap --emit-c tools/pkg/main.zov > $@.tmp
	mv $@.tmp $@

build/pkg.o: build/pkg.c
	$(CC) -std=c99 -w -Dmain=zov_pkg_main -Ilib/std -c -o $@ $<

# Upstream tcc builds with relaxed flags; zovc's strict flags do not apply.
$(TCC_STAMP):
	@if [ ! -f $(TCC_DIR)/configure ]; then \
	  echo "Initializing TinyCC submodule..."; \
	  git submodule update --init --recursive $(TCC_DIR); \
	fi
	cd $(TCC_DIR) && ./configure --prefix=/usr >/dev/null \
	  && sed -i.bak 's/^CFLAGS=.*/CFLAGS=-w -O2/' config.mak \
	  && rm -f config.mak.bak \
	  && $(MAKE) libtcc.a libtcc1.a >/dev/null
	touch $@

src/main-bootstrap.o: src/main.c include/common.h include/token.h include/ast.h $(TCC_DEP)
	$(CC) $(CFLAGS) -DZOV_BOOTSTRAP -c -o $@ $<

zovc-bootstrap: $(filter-out src/main.o,$(OBJ)) src/main-bootstrap.o $(TCC_DEP)
	$(CC) $(CFLAGS) -o $@ $(filter-out src/main.o,$(OBJ)) src/main-bootstrap.o $(LDLIBS)

zov: $(OBJ) build/pkg.o $(TCC_DEP)
	$(CC) $(CFLAGS) -o $(ZOV_EXE) $(OBJ) build/pkg.o $(LDLIBS)

src/%.o: src/%.c include/common.h include/token.h include/ast.h include/diag.h include/frontend.h $(TCC_DEP)
	$(CC) $(CFLAGS) -c -o $@ $<

build/frontend-api-test: tests/frontend_api.c src/frontend.c src/lexer.c src/ast.c src/diag.c include/frontend.h include/diag.h include/token.h
	@mkdir -p build
	$(CC) $(CFLAGS) -o $@ tests/frontend_api.c src/frontend.c src/lexer.c src/ast.c src/diag.c -lm

test-frontend-api: build/frontend-api-test
	./build/frontend-api-test

test: zovc
	sh tests/run.sh

# OS and architecture detection for release packaging
UNAME_S := $(shell uname -s)
UNAME_M := $(shell uname -m)

ifeq ($(OS),Windows_NT)
  DETECTED_OS = windows
else ifeq ($(UNAME_S),Darwin)
  DETECTED_OS = macos
else ifeq ($(UNAME_S),Linux)
  DETECTED_OS = linux
else
  DETECTED_OS = $(shell echo $(UNAME_S) | tr '[:upper:]' '[:lower:]')
endif

ifeq ($(UNAME_M),x86_64)
  DETECTED_ARCH = x86_64
else ifeq ($(UNAME_M),amd64)
  DETECTED_ARCH = x86_64
else ifeq ($(UNAME_M),aarch64)
  DETECTED_ARCH = aarch64
else ifeq ($(UNAME_M),arm64)
  DETECTED_ARCH = aarch64
else
  DETECTED_ARCH = $(UNAME_M)
endif

TARGET  ?= $(DETECTED_OS)-$(DETECTED_ARCH)
DISTDIR ?= dist

# Install one toolchain binary and compatibility command names.
install: zov zovc
	install -d "$(BINDIR)" "$(STDLIBDIR)" "$(RUNTIMEDIR)"
	install -m 755 $(ZOV_EXE) "$(BINDIR)/zov$(EXEEXT)"
ifeq ($(OS),Windows_NT)
	cp -f $(ZOV_EXE) "$(BINDIR)/zovc$(EXEEXT)"
else
	ln -sf zov "$(BINDIR)/zovc"
endif
	@if [ "$$(readlink "$(BINDIR)/sklad")" = zov ]; then rm "$(BINDIR)/sklad"; fi
	cp -R lib/std/. "$(STDLIBDIR)/"
	cp -R runtime/. "$(RUNTIMEDIR)/"
ifeq ($(USE_LIBTCC),1)
	install -d "$(TCCRUNTIMEDIR)/include"
	install -m 644 "$(TCC_DIR)/libtcc1.a" "$(TCCRUNTIMEDIR)/"
	install -m 644 "$(TCC_DIR)/include/"*.h "$(TCC_DIR)/tcclib.h" "$(TCCRUNTIMEDIR)/include/"
endif
	@echo "Zov installed successfully to $(PREFIX)"

dist: zov
	@mkdir -p "$(DISTDIR)/staging"
	$(MAKE) install PREFIX="$(abspath $(DISTDIR))/staging" USE_LIBTCC=$(USE_LIBTCC)
	install -d "$(DISTDIR)/staging/share/licenses/zov"
	install -m 644 LICENSE_GPLv3 LICENSE_BSD-2 LICENSING.md docs/licensing.md "$(DISTDIR)/staging/share/licenses/zov/"
	install -d "$(DISTDIR)/staging/share/licenses/zov/LICENSES"
	install -m 644 LICENSES/*.txt LICENSES/README.md "$(DISTDIR)/staging/share/licenses/zov/LICENSES/"
ifeq ($(USE_LIBTCC),1)
	install -d "$(DISTDIR)/staging/share/licenses/zov/tinycc"
	install -m 644 "$(TCC_DIR)/COPYING" "$(TCC_DIR)/RELICENSING" "$(DISTDIR)/staging/share/licenses/zov/tinycc/"
endif
	tar -czf "$(DISTDIR)/zov-$(TARGET).tar.gz" -C "$(DISTDIR)/staging" .
	@rm -rf "$(DISTDIR)/staging"
	@echo "Created $(DISTDIR)/zov-$(TARGET).tar.gz"

.PHONY: dist-source
dist-source:
	sh tools/dist-source.sh "$(DISTDIR)"

clean:
	rm -rf zov zovc zovc-bootstrap sklad build $(OBJ) src/main-bootstrap.o .zov-test-bin $(DISTDIR) .tcc-built

.PHONY: all test clean install dist
