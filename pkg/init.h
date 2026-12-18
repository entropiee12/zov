/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZOV_PKG_INIT_H
#define ZOV_PKG_INIT_H

/* Create missing package files without replacing existing user files. */
int pkg_init(const char *dir);

static inline int valid_package_name_char(unsigned char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
           || (c >= '0' && c <= '9') || c == '-' || c == '_';
}

#endif
