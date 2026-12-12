/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 entropiee and contributors
 */

#include "pkg.h"

#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void fatal(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
    exit(70);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    Pkg pkg;
    PkgError error;
    if (pkg_load(&pkg, argv[1], &error) != 0) {
        fprintf(stderr, "CRLF manifest parse failed at line %lu: %s\n",
                (unsigned long)error.line, error.message);
        return 1;
    }
    assert(error.code == PKG_ERROR_NONE);
    assert(strcmp(pkg.name, "crlf-fixture") == 0);
    assert(strcmp(pkg.version, "1.2.3") == 0);
    pkg_free(&pkg);
    return 0;
}
