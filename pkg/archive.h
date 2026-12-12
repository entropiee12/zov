/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZOV_PKG_ARCHIVE_H
#define ZOV_PKG_ARCHIVE_H

#include "pkg.h"

/* Extract a verified gzip-compressed tar archive into a new, empty directory.
 * Regular files, directories, safe internal links, USTAR, GNU long names, and
 * PAX path/size records are supported. Special files and unsafe links fail. */
int pkg_archive_extract_tar_gz(const char *archive_path,
                               const char *destination,
                               char *package_root,
                               size_t package_root_cap,
                               PkgError *error);

#endif
