/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZOV_PKG_CLI_H
#define ZOV_PKG_CLI_H

/* Return -1 when the requested command is not part of the package CLI. */
int pkg_native_fetch_lock(int argc, char **argv);

#endif
