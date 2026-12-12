/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZOV_PKG_CLI_H
#define ZOV_PKG_CLI_H

/* Return -1 for commands handled by the embedded package manager. */
int pkg_native_fetch_lock(int argc, char **argv);

#endif
