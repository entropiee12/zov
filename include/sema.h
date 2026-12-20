/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 entropiee and contributors
 */

#ifndef ZOV_SEMA_H
#define ZOV_SEMA_H

#include "ast.h"

/* Skip unchecked hosted bodies and their C headers in freestanding builds. */
int sema_skip_hosted_decl(const Program *prog, const Decl *d);

/* test_mode: relax the main() requirement for test-only compilations */
void sema_check(Program *prog, int allow_missing_main);

#endif /* ZOV_SEMA_H */
