/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 entropiee and contributors
 */

#ifndef ZOV_BORROW_H
#define ZOV_BORROW_H

#include "ast.h"

/* Second-class borrow & move checker; runs after sema on every
 * non-template function (instantiations included). */
void borrow_check(Program *prog);

#endif /* ZOV_BORROW_H */
