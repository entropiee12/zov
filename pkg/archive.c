/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "archive.h"
#include "gzip.h"
#include "tar_internal.h"
#include "platform.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef _WIN32
#include <io.h>
#include <fcntl.h>
#include <windows.h>
#include <direct.h>
#define archive_open _open
#define archive_fdopen _fdopen
#define archive_close _close
#define archive_chmod _chmod
#define archive_unlink _unlink
#define archive_rmdir _rmdir
#ifndef SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE
#define SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE 0x2
#endif
#else
#include <unistd.h>
#include <dirent.h>
#include <fcntl.h>
#include <sys/types.h>
#define archive_open open
#define archive_fdopen fdopen
#define archive_close close
#define archive_chmod chmod
#define archive_unlink unlink
#define archive_rmdir rmdir
#endif

#define ARCHIVE_PATH_CAP 4096
#define ARCHIVE_ENTRY_CAP 100000
#define ARCHIVE_META_CAP (1024u * 1024u)
#define ARCHIVE_EXPANDED_CAP ((uint64_t)1073741824)

static void archive_error(PkgError *error, PkgErrorCode code,
                          const char *message)
{
    if (!error)return;
    memset(error, 0, sizeof(*error));
    error->code = code;
    snprintf(error->message, sizeof(error->message), "%s", message);
}

static void archive_errorf(PkgError *error, PkgErrorCode code,
                           const char *format, const char *value)
{
    if (!error)return;
    memset(error, 0, sizeof(*error));
    error->code = code;
    snprintf(error->message, sizeof(error->message), format, value);
}

static int make_link(const char *target, const char *path, int symbolic)
{
#ifdef _WIN32
    if (symbolic)
        return CreateSymbolicLinkA(path, target,
                                   SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE)
               != 0;
    return CreateHardLinkA(path, target, NULL) != 0;
#else
    return symbolic ? symlink(target, path) == 0 : link(target, path) == 0;
#endif
}

static int directory_is_safe(const char *path)
{
#ifdef _WIN32
    DWORD attrs = GetFileAttributesA(path);
    return attrs != INVALID_FILE_ATTRIBUTES
           && (attrs & FILE_ATTRIBUTE_DIRECTORY)
           && !(attrs & FILE_ATTRIBUTE_REPARSE_POINT);
#else
    struct stat st;
    return lstat(path, &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

static int directory_is_empty(const char *path)
{
#ifdef _WIN32
    char pattern[ARCHIVE_PATH_CAP];
    WIN32_FIND_DATAA data;
    if (snprintf(pattern, sizeof(pattern), "%s/*", path)
        >= (int)sizeof(pattern))return 0;
    HANDLE handle = FindFirstFileA(pattern, &data);
    if (handle == INVALID_HANDLE_VALUE)return 0;
    int empty = 1;
    do {
        if (strcmp(data.cFileName, ".") && strcmp(data.cFileName, "..")) {
            empty = 0;
            break;
        }
    } while (FindNextFileA(handle, &data));
    FindClose(handle);
    return empty;
#else
    DIR *dir = opendir(path);
    if (!dir)return 0;
    struct dirent *entry;
    int empty = 1;
    while ((entry = readdir(dir)) != NULL) {
        if (strcmp(entry->d_name, ".") && strcmp(entry->d_name, "..")) {
            empty = 0;
            break;
        }
    }
    closedir(dir);
    return empty;
#endif
}

static int ensure_directory(const char *path)
{
    if (zov_mkdir(path, 0700) == 0)return 1;
    if (errno == EEXIST)return directory_is_safe(path);
    return 0;
}

static int make_member_path(const char *destination, const char *member,
                            char *path, size_t cap)
{
    int n;
    if (!member[0])n = snprintf(path, cap, "%s", destination);
    else n = snprintf(path, cap, "%s/%s", destination, member);
    return n >= 0 && (size_t)n < cap;
}

static int ensure_member_parents(const char *destination, const char *member,
                                 PkgError *error)
{
    char full[ARCHIVE_PATH_CAP];
    if (!make_member_path(destination, member, full, sizeof(full))) {
        archive_error(error, PKG_ERROR_VALUE,
                      "archive member path exceeds the supported limit");
        return 0;
    }
    size_t root_len = strlen(destination);
    for (size_t i = root_len; full[i]; ++i) {
        if (full[i] != '/')continue;
        char saved = full[i];
        full[i] = '\0';
        if (!ensure_directory(full)) {
            full[i] = saved;
            archive_errorf(error, PKG_ERROR_IO,
                           "cannot create archive directory: %.180s", full);
            return 0;
        }
        full[i] = saved;
    }
    return 1;
}

static int create_directory_member(const char *destination,
                                   const ArchiveEntry *entry,
                                   PkgError *error)
{
    char full[ARCHIVE_PATH_CAP];
    if (!ensure_member_parents(destination, entry->path, error)
        || !make_member_path(destination, entry->path, full, sizeof(full)))
        return 0;
    if (!ensure_directory(full)) {
        archive_errorf(error, PKG_ERROR_IO,
                       "cannot create archive directory: %.180s", full);
        return 0;
    }
    return 1;
}

static int open_new_file(const char *path)
{
#ifdef _WIN32
    return archive_open(path, _O_BINARY | _O_CREAT | _O_EXCL | _O_WRONLY,
                        _S_IREAD | _S_IWRITE);
#else
    return archive_open(path, O_CREAT | O_EXCL | O_WRONLY, 0600);
#endif
}

static int extract_regular_file(FILE *tar, const char *destination,
                                const ArchiveEntry *entry, PkgError *error)
{
    char path[ARCHIVE_PATH_CAP];
    FILE *output = NULL;
    int fd = -1;
    uint64_t remaining = entry->size;
    unsigned char buffer[16384];
    if (!ensure_member_parents(destination, entry->path, error)
        || !make_member_path(destination, entry->path, path, sizeof(path)))
        return 0;
    if (fseek(tar, entry->data_offset, SEEK_SET) != 0) {
        archive_error(error, PKG_ERROR_IO,
                      "cannot seek to archive member data");
        return 0;
    }
    fd = open_new_file(path);
    if (fd < 0) {
        archive_errorf(error, PKG_ERROR_IO,
                       "cannot create extracted file: %.180s", path);
        return 0;
    }
    output = archive_fdopen(fd, "wb");
    if (!output) {
        archive_close(fd);
        archive_unlink(path);
        archive_errorf(error, PKG_ERROR_IO,
                       "cannot open extracted file: %.180s", path);
        return 0;
    }
    while (remaining) {
        size_t count = remaining > sizeof(buffer)
                       ? sizeof(buffer) : (size_t)remaining;
        if (fread(buffer, 1, count, tar) != count
            || fwrite(buffer, 1, count, output) != count) {
            fclose(output);
            archive_unlink(path);
            archive_errorf(error, PKG_ERROR_IO,
                           "cannot write extracted file: %.180s", path);
            return 0;
        }
        remaining -= count;
    }
    int flush_failed = fflush(output) != 0;
    int close_failed = fclose(output) != 0;
    if (flush_failed || close_failed) {
        archive_unlink(path);
        archive_errorf(error, PKG_ERROR_IO,
                       "cannot finish extracted file: %.180s", path);
        return 0;
    }
    unsigned mode = (entry->mode & 0777u) | 0400u;
    if (entry->mode & 0111u)mode |= 0100u;
    if (archive_chmod(path, mode) != 0) {
        archive_unlink(path);
        archive_errorf(error, PKG_ERROR_IO,
                       "cannot set extracted file permissions: %.180s", path);
        return 0;
    }
    return 1;
}

static int create_archive_link(const char *destination,
                               const ArchiveEntry *entry, int symbolic,
                               PkgError *error)
{
    char path[ARCHIVE_PATH_CAP], target[ARCHIVE_PATH_CAP];
    if (!ensure_member_parents(destination, entry->path, error)
        || !make_member_path(destination, entry->path, path, sizeof(path)))
        return 0;
    if (symbolic) {
        if (snprintf(target, sizeof(target), "%s", entry->link_target)
            >= (int)sizeof(target))goto too_long;
    } else if (!make_member_path(destination, entry->link_target,
                                 target, sizeof(target))) {
        goto too_long;
    }
    if (!make_link(target, path, symbolic)) {
#ifdef _WIN32
        archive_errorf(error, PKG_ERROR_IO,
                       symbolic
                       ? "cannot create symbolic link (Windows privilege or filesystem support may be required): %.150s"
                       : "cannot create archive hardlink: %.180s",
                       path);
#else
        char message[256];
        snprintf(message, sizeof(message),
                 "cannot create archive link '%.160s': %.64s",
                 path, strerror(errno));
        archive_error(error, PKG_ERROR_IO, message);
#endif
        return 0;
    }
    return 1;
too_long:
    archive_error(error, PKG_ERROR_VALUE,
                  "archive link path exceeds the supported limit");
    return 0;
}

static int set_directory_modes(const char *destination, EntryList *entries,
                               PkgError *error)
{
    for (size_t done = 0; done < entries->len; ++done) {
        ArchiveEntry *selected = NULL;
        size_t selected_depth = 0;
        for (size_t i = 0; i < entries->len; ++i) {
            ArchiveEntry *entry = &entries->items[i];
            if (entry->type != ARCHIVE_DIRECTORY || !entry->path[0]
                || entry->mode == UINT32_MAX)continue;
            size_t depth = 1;
            for (const char *p = entry->path; *p; ++p)
                if (*p == '/')depth++;
            if (!selected || depth > selected_depth) {
                selected = entry;
                selected_depth = depth;
            }
        }
        if (!selected)break;
        char path[ARCHIVE_PATH_CAP];
        if (!make_member_path(destination, selected->path, path, sizeof(path)))
            return 0;
        unsigned mode = (selected->mode & 0777u) | 0700u;
        if (archive_chmod(path, mode) != 0) {
            archive_errorf(error, PKG_ERROR_IO,
                           "cannot set extracted directory permissions: %.180s",
                           path);
            return 0;
        }
        selected->mode = UINT32_MAX;
    }
    return 1;
}

static int remove_tree(const char *path)
{
#ifdef _WIN32
    DWORD attributes = GetFileAttributesA(path);
    if (attributes == INVALID_FILE_ATTRIBUTES)return 0;
    if ((attributes & FILE_ATTRIBUTE_READONLY)
        && !SetFileAttributesA(path, attributes & ~FILE_ATTRIBUTE_READONLY))
        return 0;
    if ((attributes & FILE_ATTRIBUTE_REPARSE_POINT)
        || !(attributes & FILE_ATTRIBUTE_DIRECTORY))
        return (attributes & FILE_ATTRIBUTE_DIRECTORY)
               ? RemoveDirectoryA(path) != 0 : DeleteFileA(path) != 0;
    char pattern[ARCHIVE_PATH_CAP];
    if (snprintf(pattern, sizeof(pattern), "%s/*", path)
        >= (int)sizeof(pattern))return 0;
    WIN32_FIND_DATAA data;
    HANDLE handle = FindFirstFileA(pattern, &data);
    if (handle != INVALID_HANDLE_VALUE) {
        do {
            if (!strcmp(data.cFileName, ".") || !strcmp(data.cFileName, ".."))
                continue;
            char child[ARCHIVE_PATH_CAP];
            if (snprintf(child, sizeof(child), "%s/%s", path,
                         data.cFileName) >= (int)sizeof(child)
                || !remove_tree(child)) {
                FindClose(handle);
                return 0;
            }
        } while (FindNextFileA(handle, &data));
        FindClose(handle);
    }
    return RemoveDirectoryA(path) != 0;
#else
    struct stat st;
    if (lstat(path, &st) != 0)return 0;
    if (!S_ISDIR(st.st_mode))return archive_unlink(path) == 0;
    DIR *dir = opendir(path);
    if (!dir)return 0;
    struct dirent *entry;
    int ok = 1;
    while ((entry = readdir(dir)) != NULL) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, ".."))
            continue;
        char child[ARCHIVE_PATH_CAP];
        if (snprintf(child, sizeof(child), "%s/%s", path, entry->d_name)
            >= (int)sizeof(child) || !remove_tree(child)) {
            ok = 0;
            break;
        }
    }
    closedir(dir);
    return ok && archive_rmdir(path) == 0;
#endif
}

int pkg_archive_remove_tree(const char *path)
{
    if (!path || !*path)return 0;
    return remove_tree(path);
}

static int clear_destination(const char *destination)
{
#ifdef _WIN32
    char pattern[ARCHIVE_PATH_CAP];
    if (snprintf(pattern, sizeof(pattern), "%s/*", destination)
        >= (int)sizeof(pattern))return 0;
    WIN32_FIND_DATAA data;
    HANDLE handle = FindFirstFileA(pattern, &data);
    if (handle == INVALID_HANDLE_VALUE)
        return GetLastError() == ERROR_FILE_NOT_FOUND;
    int ok = 1;
    do {
        if (!strcmp(data.cFileName, ".") || !strcmp(data.cFileName, ".."))
            continue;
        char child[ARCHIVE_PATH_CAP];
        if (snprintf(child, sizeof(child), "%s/%s", destination,
                     data.cFileName) >= (int)sizeof(child)
            || !remove_tree(child)) {
            ok = 0;
            break;
        }
    } while (FindNextFileA(handle, &data));
    FindClose(handle);
    return ok;
#else
    DIR *dir = opendir(destination);
    if (!dir)return 0;
    struct dirent *entry;
    int ok = 1;
    while ((entry = readdir(dir)) != NULL) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, ".."))
            continue;
        char child[ARCHIVE_PATH_CAP];
        if (snprintf(child, sizeof(child), "%s/%s", destination,
                     entry->d_name) >= (int)sizeof(child)
            || !remove_tree(child)) {
            ok = 0;
            break;
        }
    }
    closedir(dir);
    return ok;
#endif
}

static int select_package_root(const char *destination,
                               ArchiveEntry **sorted, size_t count,
                               char *package_root, size_t cap)
{
    ArchiveEntry *manifest = NULL;
    for (size_t i = 0; i < count; ++i)
        if (!strcmp(sorted[i]->path, "zov.toml"))manifest = sorted[i];
    if (manifest && manifest->type == ARCHIVE_FILE) {
        return snprintf(package_root, cap, "%s", destination) < (int)cap;
    }
    for (size_t i = 0; i < count; ++i) {
        const char *slash = strchr(sorted[i]->path, '/');
        size_t len;
        if (slash)len = (size_t)(slash - sorted[i]->path);
        else if (sorted[i]->type == ARCHIVE_DIRECTORY)
            len = strlen(sorted[i]->path);
        else continue;
        if (!len || len >= ARCHIVE_PATH_CAP)return 0;
        char top[ARCHIVE_PATH_CAP], root[ARCHIVE_PATH_CAP];
        memcpy(top, sorted[i]->path, len);
        top[len] = '\0';
        if (!make_member_path(destination, top, root, sizeof(root)))return 0;
        return snprintf(package_root, cap, "%s", root) < (int)cap;
    }
    return snprintf(package_root, cap, "%s", destination) < (int)cap;
}

int pkg_archive_extract_tar_gz(const char *archive_path,
                               const char *destination,
                               char *package_root,
                               size_t package_root_cap,
                               PkgError *error)
{
    FILE *input = NULL, *tar = NULL;
    EntryList entries = {0};
    ArchiveEntry **sorted = NULL;
    int result = -1;
    if (error)memset(error, 0, sizeof(*error));
    if (!archive_path || !*archive_path || !destination || !*destination
        || !package_root || !package_root_cap) {
        archive_error(error, PKG_ERROR_VALUE,
                      "invalid archive extraction arguments");
        return -1;
    }
    if (!directory_is_safe(destination) || !directory_is_empty(destination)) {
        archive_error(error, PKG_ERROR_VALUE,
                      "archive destination must be an empty safe directory");
        return -1;
    }
    input = fopen(archive_path, "rb");
    if (!input) {
        archive_errorf(error, PKG_ERROR_IO,
                       "cannot open compressed archive: %.180s", archive_path);
        goto done;
    }
    tar = tmpfile();
    if (!tar) {
        archive_error(error, PKG_ERROR_IO,
                      "cannot create decompression temporary file");
        goto done;
    }
    if (!pkg_gzip_inflate(input, tar, error) || fflush(tar) != 0
        || fseek(tar, 0, SEEK_SET) != 0) {
        if (!error || error->code == PKG_ERROR_NONE)
            archive_error(error, PKG_ERROR_IO,
                          "cannot prepare decompressed archive");
        goto done;
    }
    if (!pkg_tar_parse(tar, &entries, error)
        || !pkg_tar_validate(&entries, &sorted, error))goto done;
    for (size_t i = 0; i < entries.len; ++i) {
        ArchiveEntry *entry = &entries.items[i];
        if (entry->type == ARCHIVE_DIRECTORY) {
            if (!create_directory_member(destination, entry, error))goto done;
        } else if (entry->type == ARCHIVE_FILE
                   && !extract_regular_file(tar, destination, entry, error)) {
            goto done;
        }
    }
    for (size_t i = 0; i < entries.len; ++i)
        if (entries.items[i].type == ARCHIVE_HARDLINK
            && !create_archive_link(destination, &entries.items[i], 0,
                                    error))goto done;
    for (size_t i = 0; i < entries.len; ++i)
        if (entries.items[i].type == ARCHIVE_SYMLINK
            && !create_archive_link(destination, &entries.items[i], 1,
                                    error))goto done;
    if (!select_package_root(destination, sorted, entries.len,
                             package_root, package_root_cap)) {
        archive_error(error, PKG_ERROR_VALUE,
                      "package root path exceeds the supported limit");
        goto done;
    }
    if (!set_directory_modes(destination, &entries, error))goto done;
    result = 0;
done:
    if (input)fclose(input);
    if (tar)fclose(tar);
    if (result != 0 && directory_is_safe(destination)) {
        char primary[256] = "";
        if (error)snprintf(primary, sizeof(primary), "%s", error->message);
        if (!clear_destination(destination) && error) {
            char message[256];
            snprintf(message, sizeof(message), "%s%srollback of partial archive extraction failed",
                     primary[0] ? primary : "",
                     primary[0] ? "; " : "");
            archive_error(error, PKG_ERROR_IO, message);
        }
    }
    free(sorted);
    pkg_tar_entries_free(&entries);
    return result;
}




