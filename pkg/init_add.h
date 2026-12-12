/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZOV_PKG_INIT_ADD_H
#define ZOV_PKG_INIT_ADD_H

/* Return -1 when argv does not name an init/add command, otherwise its status. */
int pkg_native_init_add(int argc, char **argv);

#endif
