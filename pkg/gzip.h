/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZOV_PKG_GZIP_H
#define ZOV_PKG_GZIP_H

#include "pkg.h"
#include <stdio.h>

int pkg_gzip_inflate(FILE *input, FILE *output, PkgError *error);

#endif
