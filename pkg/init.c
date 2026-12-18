/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 entropiee and contributors
 */

#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "init.h"
#include "../include/zov_version.h"
#include "../lib/std/zov_compat.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#else
#include <fcntl.h>
#include <sys/types.h>
#include <unistd.h>
#endif

#define PKG_INIT_PATH_CAP 4096

static int error(const char *message)
{
    fprintf(stderr, "zov pkg: error: %s\n", message);
    return 1;
}

static int path_is_directory(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static int mkdirs(const char *path)
{
    char copy[PKG_INIT_PATH_CAP];
    size_t n = strlen(path);
    if (!n || n >= sizeof(copy))return 0;
    memcpy(copy, path, n + 1);
    for (size_t i = 1; i < n; ++i) {
        if (copy[i] != '/' && copy[i] != '\\')continue;
#ifdef _WIN32
        if (i == 2 && copy[1] == ':')continue;
#endif
        char saved = copy[i];
        copy[i] = '\0';
        if (*copy && zov_fs_mkdir(copy, 0700) != 0
            && (errno != EEXIST || !path_is_directory(copy)))return 0;
        copy[i] = saved;
    }
    if (zov_fs_mkdir(copy, 0700) == 0)return 1;
    return errno == EEXIST && path_is_directory(copy);
}

static int write_if_absent(const char *path, const char *content)
{
    int fd;
#ifdef _WIN32
    fd = _open(path, _O_CREAT | _O_EXCL | _O_WRONLY | _O_BINARY,
               _S_IREAD | _S_IWRITE);
#else
    fd = open(path, O_CREAT | O_EXCL | O_WRONLY, 0666);
#endif
    if (fd < 0) {
        if (errno != EEXIST)return 0;
#ifdef _WIN32
        DWORD attributes = GetFileAttributesA(path);
        return attributes != INVALID_FILE_ATTRIBUTES
               && !(attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
#else
        struct stat existing;
        return lstat(path, &existing) == 0 && S_ISREG(existing.st_mode);
#endif
    }
#ifdef _WIN32
    FILE *f = _fdopen(fd, "wb");
#else
    FILE *f = fdopen(fd, "wb");
#endif
    if (!f) { zov_close(fd); zov_unlink(path); return 0; }
    size_t n = strlen(content);
    int ok = fwrite(content, 1, n, f) == n && fflush(f) == 0;
    if (fclose(f) != 0)ok = 0;
    if (!ok)(void)zov_unlink(path);
    return ok;
}

static void package_name_from_dir(const char *dir, char name[128])
{
    char path[PKG_INIT_PATH_CAP], cwd[PKG_INIT_PATH_CAP];
    size_t n = strlen(dir);
    if (n >= sizeof(path))n = sizeof(path) - 1;
    memcpy(path, dir, n);
    path[n] = '\0';
    while (n > 1 && (path[n - 1] == '/' || path[n - 1] == '\\'))
        path[--n] = '\0';
    const char *base = path;
    for (const char *p = path; *p; ++p)
        if (*p == '/' || *p == '\\')base = p + 1;
    if (!strcmp(path, ".") || !*base) {
        char *cwd_result = NULL;
#ifdef _WIN32
        cwd_result = _getcwd(cwd, sizeof(cwd));
#else
        cwd_result = getcwd(cwd, sizeof(cwd));
#endif
        if (cwd_result) {
            base = cwd_result;
            for (const char *p = cwd_result; *p; ++p)
                if (*p == '/' || *p == '\\')base = p + 1;
        } else base = "app";
    }
    n = strlen(base);
    if (n >= 128)n = 127;
    for (size_t i = 0; i < n; ++i)
        name[i] = valid_package_name_char((unsigned char)base[i])
            ? base[i] : '-';
    name[n] = '\0';
    if (!n)strcpy(name, "app");
}

int pkg_init(const char *dir)
{
    char path[PKG_INIT_PATH_CAP], name[128], toml[1024], starter[512];
    if (!dir || !*dir)dir = ".";
    if (!mkdirs(dir))return error("cannot create package directory");
    int n = snprintf(path, sizeof(path), "%s/src", dir);
    if (n < 0 || (size_t)n >= sizeof(path) || !mkdirs(path))
        return error("cannot create package source directory");
    package_name_from_dir(dir, name);
    n = snprintf(toml, sizeof(toml),
                 "[package]\nname = \"%s\"\nversion = \"0.1.0\"\n"
                 "edition = \"2026\"\nzovc = \"%s\"\n\n[dependencies]\n",
                 name, ZOV_VERSION_STRING);
    if (n < 0 || (size_t)n >= sizeof(toml))return error("package template is too long");
    n = snprintf(path, sizeof(path), "%s/zov.toml", dir);
    if (n < 0 || (size_t)n >= sizeof(path) || !write_if_absent(path, toml))
        return error("cannot write zov.toml");
    n = snprintf(starter, sizeof(starter),
                 "use std::io;\n\nexport fn main() i32 = {\n"
                 "    io::println(\"hello from %s\");\n    return 0;\n};\n\n"
                 "test \"sanity\" {\n    assert(1 + 1 == 2);\n};\n", name);
    if (n < 0 || (size_t)n >= sizeof(starter))return error("starter template is too long");
    n = snprintf(path, sizeof(path), "%s/src/main.zov", dir);
    if (n < 0 || (size_t)n >= sizeof(path) || !write_if_absent(path, starter))
        return error("cannot write src/main.zov");
    n = snprintf(path, sizeof(path), "%s/.gitignore", dir);
    if (n < 0 || (size_t)n >= sizeof(path)
        || !write_if_absent(path, "/target/\n.zov-cache/\n"))
        return error("cannot write .gitignore");
    printf("initialized zov package '%s'\n", name);
    return 0;
}
