CC      ?= cc
CFLAGS   = -std=c99 -Wall -Wextra -Werror -pedantic -O2 -Iinclude
SRC      = src/lexer.c src/ast.c src/parser.c src/cimport.c src/modules.c src/pkg.c src/sema.c src/borrow.c src/codegen.c src/driver.c src/main.c src/diag.c src/frontend.c
OBJ      = $(SRC:.c=.o)
UNAME_S ?= $(shell uname -s)
UNAME_M ?= $(shell uname -m)

ifeq ($(UNAME_S),Darwin)
  USE_LIBTCC ?= 0
else
  USE_LIBTCC ?= 1
endif

PREFIX   ?= /usr/local
BINDIR   ?= $(PREFIX)/bin
LIBDIR   ?= $(PREFIX)/lib
INCDIR   ?= $(PREFIX)/include
STDLIBDIR = $(LIBDIR)/std
RUNTIMEDIR = $(INCDIR)/runtime

TCC_DIR   = vendor/tinycc
TCC_STAMP = .tcc-built
TCC_LIB   = $(TCC_DIR)/libtcc.a

LDLIBS   += -lm
ifeq ($(USE_LIBTCC),1)
TCC_DEP   = $(TCC_STAMP)
LDLIBS   += $(TCC_LIB) -ldl -lpthread
CFLAGS   += -DUSE_LIBTCC -I$(TCC_DIR)
else
TCC_DEP   =
endif

all: zov zovc sklad

# Compatibility entry points refer to the same executable.
zovc sklad: zov
	ln -sf zov $@

build/sklad.c: zovc-bootstrap tools/sklad/main.zov $(wildcard lib/std/*.zov)
	@mkdir -p build
	./zovc-bootstrap --emit-c tools/sklad/main.zov > $@.tmp
	mv $@.tmp $@

build/sklad.o: build/sklad.c
	$(CC) -std=c99 -w -Dmain=zov_sklad_main -c -o $@ $<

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

zov: $(OBJ) build/sklad.o $(TCC_DEP)
	$(CC) $(CFLAGS) -o $@ $(OBJ) build/sklad.o $(LDLIBS)

src/%.o: src/%.c include/common.h include/token.h include/ast.h include/diag.h include/frontend.h $(TCC_DEP)
	$(CC) $(CFLAGS) -c -o $@ $<

build/frontend-api-test: tests/frontend_api.c src/frontend.c src/lexer.c src/ast.c src/diag.c include/frontend.h include/diag.h include/token.h
	@mkdir -p build
	$(CC) $(CFLAGS) -o $@ tests/frontend_api.c src/frontend.c src/lexer.c src/ast.c src/diag.c -lm

test-frontend-api: build/frontend-api-test
	./build/frontend-api-test

test: zovc sklad
	sh tests/run.sh

# OS and architecture detection for release packaging
UNAME_S := $(shell uname -s)
UNAME_M := $(shell uname -m)

ifeq ($(UNAME_S),Darwin)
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
install: zov zovc sklad
	install -d "$(BINDIR)" "$(STDLIBDIR)" "$(RUNTIMEDIR)"
	install -m 755 zov "$(BINDIR)/zov"
	ln -sf zov "$(BINDIR)/zovc"
	ln -sf zov "$(BINDIR)/sklad"
	cp -R lib/std/. "$(STDLIBDIR)/"
	cp -R runtime/. "$(RUNTIMEDIR)/"
	@echo "Zov installed successfully to $(PREFIX)"

dist: zov
	@mkdir -p "$(DISTDIR)/staging"
	$(MAKE) install PREFIX="$(abspath $(DISTDIR))/staging" USE_LIBTCC=$(USE_LIBTCC)
	tar -czf "$(DISTDIR)/zov-$(TARGET).tar.gz" -C "$(DISTDIR)/staging" .
	@rm -rf "$(DISTDIR)/staging"
	@echo "Created $(DISTDIR)/zov-$(TARGET).tar.gz"

clean:
	rm -rf zov zovc zovc-bootstrap sklad build $(OBJ) src/main-bootstrap.o .zov-test-bin $(DISTDIR) .tcc-built

.PHONY: all test clean install dist
