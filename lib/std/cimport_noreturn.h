/* Test fixture (ENT-62 regression): lets the test suite drive the cimport
 * declaration parser through the C11 _Noreturn specifier that FreeBSD
 * headers use for e.g. "_Noreturn void abort(void);".  The definition ships
 * in the fixture so the emitted C links on every host.  Not part of the
 * stdlib API.
 *
 * The specifier is spelled via a version guard because the emitted C is
 * also swept under -std=c99 -pedantic-errors, where _Noreturn does not
 * exist; the cimport preprocess runs in the compiler's default (gnu17)
 * mode, where the bare _Noreturn token reaches the parser. */
#if __STDC_VERSION__ >= 201112
#define ZOV_CIMPORT_NORETURN _Noreturn
#else
#define ZOV_CIMPORT_NORETURN
#endif

static inline ZOV_CIMPORT_NORETURN void zov_cimport_die(void) { for (;;) {} }
