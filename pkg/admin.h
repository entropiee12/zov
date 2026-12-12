/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZOV_PKG_ADMIN_H
#define ZOV_PKG_ADMIN_H

/* argv starts after the command name. */
int pkg_admin_install(int argc, char **argv, const char *compiler);
/* argv starts with the toolchain subcommand, or is empty for "status". */
int pkg_admin_toolchain(int argc, char **argv, const char *home,
                        const char *compiler);

#endif
