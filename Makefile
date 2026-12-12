.POSIX:

USE_LIBTCC = auto
USE_NATIVE_PKG = 0
UNAME_S =
UNAME_M =
TARGET =
PREFIX = /usr/local
BINDIR = $(PREFIX)/bin
LIBDIR = $(PREFIX)/lib
INCDIR = $(PREFIX)/include
DISTDIR = dist
BUILD_OPTIONS = "$(USE_LIBTCC)" "$(UNAME_S)" \
           "$(UNAME_M)" "$(TARGET)" "$(TCC_MAKE)"
PATHS = "BINDIR=$(BINDIR)" "LIBDIR=$(LIBDIR)" "INCDIR=$(INCDIR)" "DISTDIR=$(DISTDIR)"
TCC_MAKE =
NATIVE_PKG_ENV = USE_NATIVE_PKG="$(USE_NATIVE_PKG)"

all: zovc

zov: FORCE
	+$(NATIVE_PKG_ENV) sh tools/compiler-build.sh $(MAKE) $(BUILD_OPTIONS) build

zovc: zov FORCE
	+$(NATIVE_PKG_ENV) sh tools/compiler-build.sh $(MAKE) $(BUILD_OPTIONS) alias

zovc-bootstrap build/pkg.c: FORCE
	+sh tools/compiler-build.sh $(MAKE) $(BUILD_OPTIONS) '$@'

test: zovc FORCE
	sh tests/test-mkdtemp.sh
	ZOV_TEST_MAKE="$(MAKE)" sh tests/run.sh

test-frontend-api: FORCE
	+sh tools/compiler-build.sh $(MAKE) $(BUILD_OPTIONS) '$@'

test-analysis-api: FORCE
	+sh tools/compiler-build.sh $(MAKE) $(BUILD_OPTIONS) '$@'

test-pkg-native: FORCE
	+sh tools/compiler-build.sh $(MAKE) $(BUILD_OPTIONS) '$@'
	+NATIVE_PKG_TEST=1 USE_NATIVE_PKG=1 sh tools/compiler-build.sh $(MAKE) $(BUILD_OPTIONS) alias
	+@status=0; sh tests/pkg_native_cli.sh "$$(pwd)/zov" || status=$$?; \
	    $(NATIVE_PKG_ENV) sh tools/compiler-build.sh $(MAKE) $(BUILD_OPTIONS) alias || exit $$?; \
	    exit "$$status"

install dist: FORCE
	@if [ "$(USE_NATIVE_PKG)" != 0 ]; then printf "%s\n" "Install and dist require USE_NATIVE_PKG=0." >&2; exit 2; fi
	+sh tools/compiler-build.sh $(MAKE) $(BUILD_OPTIONS) alias
	+sh tools/compiler-build.sh $(MAKE) $(BUILD_OPTIONS) '$@' $(PATHS)

dist-source: FORCE
	sh tools/dist-source.sh "$(DISTDIR)"

clean: FORCE
	+sh tools/compiler-build.sh $(MAKE) $(BUILD_OPTIONS) clean "DISTDIR=$(DISTDIR)"

FORCE:
