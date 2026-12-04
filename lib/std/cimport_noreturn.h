/* Test fixture (ENT-62 regression): lets the test suite drive the cimport
 * declaration parser through the C11 _Noreturn specifier that FreeBSD
 * headers use for e.g. "_Noreturn void abort(void);".  The definition ships
 * in the fixture so the emitted C links on every host.  Not part of the
 * stdlib API. */
static inline _Noreturn void zov_cimport_die(void) { for (;;) {} }
