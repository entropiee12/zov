/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ZOV_PKG_TAR_INTERNAL_H
#define ZOV_PKG_TAR_INTERNAL_H

#include "pkg.h"
#include <stdio.h>
#include <stddef.h>
#include <stdint.h>

typedef enum ArchiveEntryType {
    ARCHIVE_FILE,
    ARCHIVE_DIRECTORY,
    ARCHIVE_SYMLINK,
    ARCHIVE_HARDLINK
} ArchiveEntryType;

typedef struct ArchiveEntry {
    char *path;
    char *link_target;
    uint64_t size;
    long data_offset;
    ArchiveEntryType type;
    unsigned mode;
} ArchiveEntry;

typedef struct EntryList {
    ArchiveEntry *items;
    size_t len;
    size_t cap;
} EntryList;

int pkg_tar_parse(FILE *file, EntryList *entries, PkgError *error);
int pkg_tar_validate(EntryList *entries, ArchiveEntry ***sorted_out,
                     PkgError *error);
void pkg_tar_entries_free(EntryList *entries);

#endif
