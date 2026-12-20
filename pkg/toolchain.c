/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 entropiee and contributors
 */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "admin.h"
#include "archive.h"
#include "download.h"
#include "integrity.h"
#include "pkg.h"
#include "../lib/std/zov_compat.h"

#include <ctype.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef _WIN32
#include <windows.h>
#include <io.h>
#include <process.h>
#define pkg_getpid _getpid
#define pkg_access _access
#else
#include <dirent.h>
#include <unistd.h>
#define pkg_getpid getpid
#define pkg_access access
#endif

char *zov_realpath(const char *path, char *resolved);
int zov_run_argv(const char *path, char *const argv[]);
int zov_mkdir(const char *path, unsigned mode);

static int path_entry_exists(const char *path, int *exists)
{
#ifdef _WIN32
    DWORD attributes = GetFileAttributesA(path);
    if (attributes != INVALID_FILE_ATTRIBUTES) {
        *exists = 1;
        return 1;
    }
    DWORD error = GetLastError();
    if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) {
        *exists = 0;
        return 1;
    }
    return 0;
#else
    struct stat st;
    if (lstat(path, &st) == 0) {
        *exists = 1;
        return 1;
    }
    if (errno == ENOENT) {
        *exists = 0;
        return 1;
    }
    return 0;
#endif
}

static int toolchain_directory(const char *path)
{
#ifdef _WIN32
    DWORD attributes = GetFileAttributesA(path);
    return attributes != INVALID_FILE_ATTRIBUTES
           && (attributes & FILE_ATTRIBUTE_DIRECTORY)
           && !(attributes & FILE_ATTRIBUTE_REPARSE_POINT);
#else
    struct stat st;
    return lstat(path, &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

static int compare_names(const void *a, const void *b)
{
    const char *const *left = (const char *const *)a;
    const char *const *right = (const char *const *)b;
    return strcmp(*left, *right);
}

static int list_toolchains(const char *directory)
{
    char **names = NULL;
    size_t count = 0, capacity = 0;
#ifdef _WIN32
    char pattern[PKG_ADMIN_PATH_CAP];
    WIN32_FIND_DATAA data;
    HANDLE handle;
    if (snprintf(pattern, sizeof(pattern), "%s/*", directory)
        >= (int)sizeof(pattern))return 0;
    handle = FindFirstFileA(pattern, &data);
    if (handle != INVALID_HANDLE_VALUE) {
        do {
            if (!strcmp(data.cFileName, ".") || !strcmp(data.cFileName, ".."))
                continue;
            if (!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                || (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
                continue;
            if (count == capacity) {
                size_t next = capacity ? capacity * 2 : 8;
                char **grown = (char **)realloc(names, next * sizeof(*names));
                if (!grown) { FindClose(handle); goto fail; }
                names = grown; capacity = next;
            }
            names[count] = (char *)malloc(strlen(data.cFileName) + 1);
            if (!names[count]) { FindClose(handle); goto fail; }
            strcpy(names[count++], data.cFileName);
        } while (FindNextFileA(handle, &data));
        FindClose(handle);
    }
#else
    DIR *dir = opendir(directory);
    if (!dir)return 0;
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        char candidate[PKG_ADMIN_PATH_CAP];
        struct stat candidate_st;
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, ".."))
            continue;
        if (!pkg_admin_join_path(candidate, sizeof(candidate), directory, entry->d_name)
            || lstat(candidate, &candidate_st) != 0
            || !S_ISDIR(candidate_st.st_mode))continue;
        if (count == capacity) {
            size_t next = capacity ? capacity * 2 : 8;
            char **grown = (char **)realloc(names, next * sizeof(*names));
            if (!grown) { closedir(dir); goto fail; }
            names = grown; capacity = next;
        }
        names[count] = (char *)malloc(strlen(entry->d_name) + 1);
        if (!names[count]) { closedir(dir); goto fail; }
        strcpy(names[count++], entry->d_name);
    }
    closedir(dir);
#endif
    qsort(names, count, sizeof(*names), compare_names);
    puts("installed toolchains:");
    if (!count)printf("  (none in %s)\n", directory);
    for (size_t i = 0; i < count; ++i)printf("%s\n", names[i]);
    for (size_t i = 0; i < count; ++i)free(names[i]);
    free(names);
    return 1;
fail:
    for (size_t i = 0; i < count; ++i)free(names[i]);
    free(names);
    return 0;
}

static int toolchain_target(char *target, size_t cap)
{
    const char *os = "", *arch = "";
    int n;
#ifdef _WIN32
    os = "windows";
#elif defined(__APPLE__)
    os = "macos";
#elif defined(__linux__)
    os = "linux";
#elif defined(__FreeBSD__)
    os = "freebsd";
#else
    (void)target;
    (void)cap;
    return 0;
#endif
#if defined(__x86_64__) || defined(_M_X64)
    arch = "x86_64";
#elif defined(__aarch64__) || defined(_M_ARM64)
    arch = "aarch64";
#else
    (void)target;
    (void)cap;
    return 0;
#endif
#ifdef _WIN32
    /* The release workflow currently publishes Windows x86-64 only. */
    if (strcmp(arch, "x86_64"))return 0;
#endif
    if (!os[0] || !arch[0])return 0;
    n = snprintf(target, cap, "%s-%s", os, arch);
    return n >= 0 && (size_t)n < cap;
}

static int normalize_release_tag(const char *requested, char *tag,
                                 size_t cap)
{
    size_t len;
    int n;
    if (!requested || !*requested)return 0;
    len = strlen(requested);
    if (len > 96)return 0;
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)requested[i];
        if (!isalnum(c) && c != '.' && c != '-' && c != '_')return 0;
    }
    if (!strcmp(requested, "latest"))n = snprintf(tag, cap, "latest");
    else if (isdigit((unsigned char)requested[0]))
        n = snprintf(tag, cap, "v%s", requested);
    else n = snprintf(tag, cap, "%s", requested);
    return n >= 0 && (size_t)n < cap;
}

static int release_argument_tag(const char *requested, const char *asset,
                                char *tag, size_t cap)
{
    static const char version_prefix[] =
        "https://github.com/entropiee12/zov/releases/download/";
    static const char latest_prefix[] =
        "https://github.com/entropiee12/zov/releases/latest/download/";
    const char *tail;
    const char *slash;
    if (!requested || !*requested)return 0;
    if (!strncmp(requested, latest_prefix, sizeof(latest_prefix) - 1)) {
        tail = requested + sizeof(latest_prefix) - 1;
        if (strchr(tail, '/') || strchr(tail, '?') || strchr(tail, '#')
            || strchr(tail, '\\') || strcmp(tail, asset))return 0;
        return normalize_release_tag("latest", tag, cap);
    }
    if (!strncmp(requested, version_prefix, sizeof(version_prefix) - 1)) {
        tail = requested + sizeof(version_prefix) - 1;
        slash = strchr(tail, '/');
        if (!slash || strchr(slash + 1, '/') || strchr(tail, '?')
            || strchr(tail, '#') || strchr(tail, '\\')
            || strcmp(slash + 1, asset))return 0;
        size_t tag_len = (size_t)(slash - tail);
        char input_tag[128];
        if (!tag_len || tag_len >= cap || tag_len >= sizeof(input_tag))return 0;
        memcpy(input_tag, tail, tag_len);
        input_tag[tag_len] = '\0';
        if (!normalize_release_tag(input_tag, tag, cap))return 0;
        return strcmp(input_tag, tag) == 0;
    }
    return normalize_release_tag(requested, tag, cap);
}

static int release_base_url(const char *tag, char *url, size_t cap)
{
    const char *root = "https://github.com/entropiee12/zov/releases";
    size_t root_len;
    int n;
#ifdef ZOV_PKG_TEST
    const char *test_root = getenv("ZOV_TEST_RELEASE_BASE_URL");
    if (test_root && *test_root)root = test_root;
#endif
    root_len = strlen(root);
    while (root_len > 1 && root[root_len - 1] == '/')root_len--;
    if (root_len >= cap)return 0;
    char trimmed[PKG_ADMIN_PATH_CAP];
    memcpy(trimmed, root, root_len);
    trimmed[root_len] = '\0';
    if (!strcmp(tag, "latest"))
        n = snprintf(url, cap, "%s/latest/download", trimmed);
    else
        n = snprintf(url, cap, "%s/download/%s", trimmed, tag);
    return n >= 0 && (size_t)n < cap;
}

static int sha256sums_entry(const char *manifest, const char *asset,
                            char digest[65])
{
    size_t matches = 0;
    const char *line = manifest;
    while (*line) {
        const char *end = strchr(line, '\n');
        size_t len = end ? (size_t)(end - line) : strlen(line);
        size_t name_at;
        if (len && line[len - 1] == '\r')len--;
        if (len >= 67 && line[64] == ' '
            && (line[65] == ' ' || line[65] == '*')) {
            name_at = 66;
            if (strlen(asset) == len - name_at
                && memcmp(line + name_at, asset, len - name_at) == 0) {
                char candidate[65];
                memcpy(candidate, line, 64);
                candidate[64] = '\0';
                if (!pkg_sha256_valid_hex(candidate))return 0;
                for (size_t i = 0; i < 64; ++i) {
                    char c = candidate[i];
                    digest[i] = c >= 'A' && c <= 'F'
                                    ? (char)(c - 'A' + 'a') : c;
                }
                digest[64] = '\0';
                matches++;
            }
        }
        if (!end)break;
        line = end + 1;
    }
    return matches == 1;
}

static int toolchain_layout_valid(const char *root)
{
    char bin[PKG_ADMIN_PATH_CAP], zov[PKG_ADMIN_PATH_CAP];
    char zovc[PKG_ADMIN_PATH_CAP], stdlib[PKG_ADMIN_PATH_CAP];
    char runtime[PKG_ADMIN_PATH_CAP], runtime_header[PKG_ADMIN_PATH_CAP];
    if (!pkg_admin_join_path(bin, sizeof(bin), root, "bin")
        || !pkg_admin_join_path(zov, sizeof(zov), bin,
#ifdef _WIN32
                                "zov.exe")
#else
                                "zov")
#endif
        || !pkg_admin_join_path(zovc, sizeof(zovc), bin,
#ifdef _WIN32
                                "zovc.exe")
#else
                                "zovc")
#endif
        || !pkg_admin_join_path(stdlib, sizeof(stdlib), root, "lib/std")
        || !pkg_admin_join_path(runtime, sizeof(runtime), root, "include/runtime")
        || !pkg_admin_join_path(runtime_header, sizeof(runtime_header), runtime,
                                "zov_rt.h"))return 0;
    if (!toolchain_directory(bin) || !pkg_admin_regular_file(zov)
        || !toolchain_directory(stdlib) || !toolchain_directory(runtime)
        || !pkg_admin_regular_file(runtime_header))return 0;
#ifdef _WIN32
    if (!pkg_admin_regular_file(zovc))return 0;
#else
    if (pkg_admin_regular_file(zovc)) {
        /* A regular compatibility executable is also valid. */
    } else {
        char link_target[16];
        ssize_t link_len = readlink(zovc, link_target, sizeof(link_target) - 1);
        if (link_len != 3)return 0;
        link_target[link_len] = '\0';
        if (strcmp(link_target, "zov"))return 0;
    }
    if (pkg_access(zov, X_OK) != 0)return 0;
#endif
    return 1;
}

static int install_toolchain_release(const char *requested,
                                     const char *toolchains,
                                     const char *home)
{
    char tag[128], target[64], asset[128], base_url[PKG_ADMIN_PATH_CAP];
    char manifest_url[PKG_ADMIN_PATH_CAP], archive_url[PKG_ADMIN_PATH_CAP];
    char manifest[65537], digest[65], cache_dir[PKG_ADMIN_PATH_CAP];
    char archive_path[PKG_ADMIN_PATH_CAP], destination[PKG_ADMIN_PATH_CAP];
    char staging[PKG_ADMIN_PATH_CAP], package_root[PKG_ADMIN_PATH_CAP];
    PkgError error;
    int staged = 0;
    if (!toolchain_target(target, sizeof(target))) {
        fprintf(stderr,
                "zov pkg: no official release archive for this operating system and architecture\n");
        return 1;
    }
    if (snprintf(asset, sizeof(asset), "zov-%s.tar.gz", target)
        >= (int)sizeof(asset)) {
        fprintf(stderr, "zov pkg: toolchain asset name is too long\n");
        return 1;
    }
    if (!release_argument_tag(requested, asset, tag, sizeof(tag))) {
        fprintf(stderr,
                "usage: zov pkg toolchain install <release-tag|latest|official-release-url>\n");
        return 1;
    }
    if (!release_base_url(tag, base_url, sizeof(base_url))
        || snprintf(manifest_url, sizeof(manifest_url), "%s/SHA256SUMS",
                    base_url) >= (int)sizeof(manifest_url)
        || snprintf(archive_url, sizeof(archive_url), "%s/%s", base_url,
                    asset) >= (int)sizeof(archive_url)
        || !pkg_admin_join_path(cache_dir, sizeof(cache_dir), home,
                                "cache/toolchains")) {
        fprintf(stderr, "zov pkg: toolchain release path is too long\n");
        return 1;
    }
    if (!pkg_admin_join_path(destination, sizeof(destination), toolchains, tag)) {
        fprintf(stderr, "zov pkg: toolchain destination path is too long\n");
        return 1;
    }
    {
        int exists;
        if (!path_entry_exists(destination, &exists)) {
            fprintf(stderr, "zov pkg: cannot inspect toolchain destination %s\n",
                    destination);
            return 1;
        }
        if (exists) {
            fprintf(stderr,
                    "zov pkg: toolchain %s already exists; remove it before reinstalling\n",
                    tag);
            return 1;
        }
    }
    if (!pkg_admin_ensure_directory_tree(cache_dir)) {
        fprintf(stderr, "zov pkg: cannot create toolchain download cache\n");
        return 1;
    }
    memset(&error, 0, sizeof(error));
    if (pkg_download_text(manifest_url, manifest, sizeof(manifest), &error) != 0) {
        fprintf(stderr, "zov pkg: cannot download release checksums: %s\n",
                error.message);
        return 1;
    }
    if (!sha256sums_entry(manifest, asset, digest)) {
        fprintf(stderr,
                "zov pkg: release checksum manifest has no unique valid entry for %s\n",
                asset);
        return 1;
    }
    memset(&error, 0, sizeof(error));
    if (pkg_download_verified_https(archive_url, digest, cache_dir,
                                    archive_path, sizeof(archive_path),
                                    &error) != 0) {
        fprintf(stderr, "zov pkg: cannot download verified toolchain archive: %s\n",
                error.message);
        return 1;
    }
    for (unsigned attempt = 0; attempt < 100; ++attempt) {
        int n = snprintf(staging, sizeof(staging), "%s/.toolchain-install-%ld-%u",
                         toolchains, (long)pkg_getpid(), attempt);
        if (n < 0 || (size_t)n >= sizeof(staging)) {
            fprintf(stderr, "zov pkg: toolchain staging path is too long\n");
            return 1;
        }
        if (zov_mkdir(staging, 0700) == 0) {
            staged = 1;
            break;
        }
        if (errno != EEXIST) {
            fprintf(stderr, "zov pkg: cannot create toolchain staging directory\n");
            return 1;
        }
    }
    if (!staged) {
        fprintf(stderr, "zov pkg: cannot allocate a toolchain staging directory\n");
        return 1;
    }
    memset(&error, 0, sizeof(error));
    if (pkg_archive_extract_tar_gz(archive_path, staging, package_root,
                                   sizeof(package_root), &error) != 0) {
        fprintf(stderr, "zov pkg: cannot safely extract toolchain: %s\n",
                error.message);
        goto fail;
    }
    if (!toolchain_layout_valid(staging)) {
        fprintf(stderr,
                "zov pkg: release archive does not contain a valid Zov toolchain layout\n");
        goto fail;
    }
    if (zov_fs_rename(staging, destination) != 0) {
        fprintf(stderr, "zov pkg: cannot publish toolchain to %s\n", destination);
        goto fail;
    }
    printf("zov pkg: toolchain %s installed to %s\n", tag, destination);
    return 0;
fail:
    if (!pkg_archive_remove_tree(staging))
        fprintf(stderr, "zov pkg: could not remove partial toolchain at %s\n",
                staging);
    return 1;
}

int pkg_admin_toolchain(int argc, char **argv, const char *home,
                        const char *compiler)
{
    const char *sub = argc > 0 && argv[0] ? argv[0] : "status";
    char directory[PKG_ADMIN_PATH_CAP];
    if (!home || !*home)home = "/tmp/.zov";
    if (!pkg_admin_join_path(directory, sizeof(directory), home, "toolchains")) {
        fprintf(stderr, "zov pkg: toolchain directory is too long\n");
        return 1;
    }
    if (!strcmp(sub, "status")) {
        char *version_argv[] = {(char *)"zovc", (char *)"--version", NULL};
        if (!compiler || !*compiler)compiler = "zovc";
        fputs("active toolchain: ", stdout);
        fflush(stdout);
        if (zov_run_argv(compiler, version_argv) != 0)return 1;
        struct stat st;
        if (stat("zov.toml", &st) == 0 && S_ISREG(st.st_mode)) {
            Pkg package;
            PkgError error;
            memset(&package, 0, sizeof(package));
            memset(&error, 0, sizeof(error));
            if (pkg_load(&package, "zov.toml", &error) == 0
                && package.min_zovc[0])
                printf("package minimum required compiler: %s\n",
                       package.min_zovc);
            pkg_free(&package);
        }
        return 0;
    }
    if (!strcmp(sub, "list")) {
        if (!pkg_admin_ensure_directory_tree(directory)) {
            fprintf(stderr, "zov pkg: cannot create toolchain directory %s\n",
                    directory);
            return 1;
        }
        return list_toolchains(directory) ? 0 : 1;
    }
    if (!strcmp(sub, "install")) {
        if (argc < 2 || !argv[1]) {
            fprintf(stderr,
                    "usage: zov pkg toolchain install <release-tag|latest|official-release-url>\n");
            return 1;
        }
        if (!pkg_admin_ensure_directory_tree(directory)) {
            fprintf(stderr, "zov pkg: cannot create toolchain directory %s\n",
                    directory);
            return 1;
        }
        return install_toolchain_release(argv[1], directory, home);
    }
    fprintf(stderr, "zov pkg toolchain: unknown subcommand '%s'\n", sub);
    return 1;
}
