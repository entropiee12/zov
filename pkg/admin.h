/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZOV_PKG_ADMIN_H
#define ZOV_PKG_ADMIN_H

#include <stddef.h>

enum { PKG_ADMIN_PATH_CAP = 4096 };

/* argv starts after the command name. */
int pkg_admin_install(int argc, char **argv, const char *compiler);
/* argv starts with the toolchain subcommand, or is empty for "status". */
int pkg_admin_toolchain(int argc, char **argv, const char *home,
                        const char *compiler);

/* Shared path helpers used by the package install and toolchain modules. */
int pkg_admin_ensure_directory_tree(const char *path);
int pkg_admin_join_path(char *out, size_t cap, const char *left,
                        const char *right);
int pkg_admin_regular_file(const char *path);

#endif
