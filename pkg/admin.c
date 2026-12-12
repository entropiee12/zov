/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 entropiee and contributors
 */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "admin.h"
#include "pkg.h"
#include "../lib/std/zov_compat.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef _WIN32
#include <windows.h>
#include <io.h>
#define pkg_access _access
#define pkg_chmod _chmod
#define pkg_fdopen _fdopen
#else
#include <dirent.h>
#include <unistd.h>
#define pkg_access access
#define pkg_chmod chmod
#define pkg_fdopen fdopen
#endif

#define PKG_ADMIN_PATH_CAP 4096

char *zov_realpath(const char *path, char *resolved);
int zov_run_argv(const char *path, char *const argv[]);
int zov_mkdir(const char *path, unsigned mode);

static int path_is_directory(const char *path)
{
#ifdef _WIN32
    DWORD attributes = GetFileAttributesA(path);
    return attributes != INVALID_FILE_ATTRIBUTES
           && (attributes & FILE_ATTRIBUTE_DIRECTORY);
#else
    struct stat st;
    /* Prefixes may intentionally traverse symlinked directories, including
     * macOS's /var alias. Windows accepts the corresponding reparse dirs. */
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

static int ensure_directory_tree(const char *path)
{
    char copy[PKG_ADMIN_PATH_CAP];
    size_t length = strlen(path);
    if (!length || length >= sizeof(copy))return 0;
    memcpy(copy, path, length + 1);
    for (size_t i = 1; i < length; ++i) {
        if (copy[i] != '/' && copy[i] != '\\')continue;
#ifdef _WIN32
        if (i == 2 && copy[1] == ':')continue;
#endif
        char saved = copy[i];
        copy[i] = '\0';
        if (*copy && zov_mkdir(copy, 0755) != 0
            && (errno != EEXIST || !path_is_directory(copy))) {
            copy[i] = saved;
            return 0;
        }
        copy[i] = saved;
    }
    if (zov_mkdir(copy, 0755) == 0)return 1;
    return errno == EEXIST && path_is_directory(copy);
}

static int join_path(char *out, size_t cap, const char *left,
                     const char *right)
{
    size_t n = strlen(left);
    int sep = n && left[n - 1] != '/' && left[n - 1] != '\\';
    int written = snprintf(out, cap, "%s%s%s", left, sep ? "/" : "", right);
    return written >= 0 && (size_t)written < cap;
}

static int valid_executable_name(const char *name)
{
    if (!name || !*name || !strcmp(name, "zov") || !strcmp(name, "zovc")
        || name[0] == '-')return 0;
    for (const unsigned char *p = (const unsigned char *)name; *p; ++p)
        if (!( (*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z')
               || (*p >= '0' && *p <= '9') || *p == '-' || *p == '_'))
            return 0;
    return 1;
}

static int regular_file(const char *path)
{
#ifdef _WIN32
    DWORD a = GetFileAttributesA(path);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY)
           && !(a & FILE_ATTRIBUTE_REPARSE_POINT);
#else
    struct stat st;
    return lstat(path, &st) == 0 && S_ISREG(st.st_mode);
#endif
}

static int copy_executable(const char *source, const char *destination)
{
    FILE *in = NULL, *out = NULL;
    char temp[PKG_ADMIN_PATH_CAP];
    char parent[PKG_ADMIN_PATH_CAP];
    int fd = -1, ok = 0;
    size_t n;
    unsigned char buffer[16384];
    temp[0] = '\0';
    if (!regular_file(source))goto done;
    size_t destination_length = strlen(destination);
    if (destination_length >= sizeof(parent))goto done;
    memcpy(parent, destination, destination_length + 1);
    char *slash = strrchr(parent, '/');
    char *backslash = strrchr(parent, '\\');
    if (!slash || (backslash && backslash > slash))slash = backslash;
    if (!slash)goto done;
    *slash = '\0';
    if (snprintf(temp, sizeof(temp), "%s/.zov-install-XXXXXX", parent)
        >= (int)sizeof(temp))goto done;
    fd = zov_mkstemp(temp);
    if (fd < 0)goto done;
    in = fopen(source, "rb");
    out = pkg_fdopen(fd, "wb");
    if (out)fd = -1; /* fdopen owns the descriptor from this point on. */
    if (!in || !out)goto done;
    while ((n = fread(buffer, 1, sizeof(buffer), in)) != 0)
        if (fwrite(buffer, 1, n, out) != n)goto done;
    if (ferror(in) || fflush(out) != 0)goto done;
    if (fclose(out) != 0) {
        out = NULL;
        goto done;
    }
    out = NULL;
    if (fclose(in) != 0) {
        in = NULL;
        goto done;
    }
    in = NULL;
#ifndef _WIN32
    if (pkg_chmod(temp, 0755) != 0)goto done;
#endif
    if (zov_rename(temp, destination) != 0)goto done;
    ok = 1;
done:
    if (in)fclose(in);
    if (out)fclose(out);
    if (fd >= 0)zov_close(fd);
    if (!ok && temp[0]) (void)zov_unlink(temp);
    return ok;
}

int pkg_admin_install(int argc, char **argv, const char *compiler)
{
    const char *source_arg, *prefix, *home;
    char source[PKG_ADMIN_PATH_CAP], manifest[PKG_ADMIN_PATH_CAP];
    char target_dir[PKG_ADMIN_PATH_CAP];
    char bin[PKG_ADMIN_PATH_CAP], output[PKG_ADMIN_PATH_CAP];
    char destination[PKG_ADMIN_PATH_CAP];
    char cwd[PKG_ADMIN_PATH_CAP];
    char compiler_resolved[PKG_ADMIN_PATH_CAP];
    char exe_output[PKG_ADMIN_PATH_CAP];
    Pkg package;
    PkgError error;
    int rc;
    char *build_argv[] = {(char *)"zovc", (char *)"build", (char *)"--release", NULL};

    if (argc != 1 && argc != 3) {
        fprintf(stderr, "usage: zovc pkg install PATH [--prefix DIR]\n");
        return 1;
    }
    source_arg = argv[0];
    if (!source_arg || !*source_arg) {
        fprintf(stderr, "zov pkg: provide a path to a local Zov package\n");
        return 1;
    }
    if (argc == 3) {
        if (strcmp(argv[1], "--prefix") || !argv[2] || !*argv[2]) {
            fprintf(stderr, "usage: zovc pkg install PATH [--prefix DIR]\n");
            return 1;
        }
        prefix = argv[2];
    } else {
        home = getenv("HOME");
        if (!home || !*home) {
            fprintf(stderr, "zov pkg: set HOME or pass --prefix DIR\n");
            return 1;
        }
        static char local_prefix[PKG_ADMIN_PATH_CAP];
        if (!join_path(local_prefix, sizeof(local_prefix), home, ".local")) {
            fprintf(stderr, "zov pkg: install prefix is too long\n");
            return 1;
        }
        prefix = local_prefix;
    }
    if (!zov_realpath(source_arg, source)) {
        fprintf(stderr, "zov pkg: cannot resolve package path %s\n", source_arg);
        return 1;
    }
    if (!join_path(manifest, sizeof(manifest), source, "zov.toml")) {
        fprintf(stderr, "zov pkg: package path is too long\n");
        return 1;
    }
    memset(&package, 0, sizeof(package));
    memset(&error, 0, sizeof(error));
    if (pkg_load(&package, manifest, &error) != 0
        || !valid_executable_name(package.name)) {
        fprintf(stderr, "zov pkg: expected a Zov package with a valid executable name at %s\n",
                source_arg);
        pkg_free(&package);
        return 1;
    }
    if (!join_path(bin, sizeof(bin), prefix, "bin")
        || !join_path(target_dir, sizeof(target_dir), source, "target")
        || !join_path(output, sizeof(output), target_dir, package.name)
        || !join_path(destination, sizeof(destination), bin, package.name)
        || snprintf(exe_output, sizeof(exe_output), "%s.exe", output)
           >= (int)sizeof(exe_output)) {
        fprintf(stderr, "zov pkg: package or destination path is too long\n");
        pkg_free(&package);
        return 1;
    }
    if (zov_getcwd(cwd, sizeof(cwd)) == NULL) {
        fprintf(stderr, "zov pkg: cannot resolve current directory\n");
        pkg_free(&package);
        return 1;
    }
    if (!compiler || !*compiler)compiler = "zovc";
    if (strchr(compiler, '/') || strchr(compiler, '\\')) {
        if (!zov_realpath(compiler, compiler_resolved)) {
            fprintf(stderr, "zov pkg: cannot resolve compiler %s\n", compiler);
            pkg_free(&package);
            return 1;
        }
        compiler = compiler_resolved;
    }
    if (zov_chdir(source) != 0) {
        fprintf(stderr, "zov pkg: cannot enter %s\n", source_arg);
        pkg_free(&package);
        return 1;
    }
    rc = zov_run_argv(compiler, build_argv);
    if (zov_chdir(cwd) != 0) {
        fprintf(stderr, "zov pkg: cannot return to original directory\n");
        pkg_free(&package);
        return 1;
    }
    if (rc != 0) {
        pkg_free(&package);
        return rc < 0 ? 1 : rc;
    }
    if (!regular_file(output)) {
#ifdef _WIN32
        if (regular_file(exe_output)) {
            char exe_destination[PKG_ADMIN_PATH_CAP];
            strcpy(output, exe_output);
            if (snprintf(exe_destination, sizeof(exe_destination), "%s.exe",
                         destination) >= (int)sizeof(exe_destination)) {
                fprintf(stderr, "zov pkg: destination path is too long\n");
                pkg_free(&package);
                return 1;
            }
            strcpy(destination, exe_destination);
        } else
#endif
        {
            fprintf(stderr, "zov pkg: compiler did not produce %s\n", output);
            pkg_free(&package);
            return 1;
        }
    }
    if (!ensure_directory_tree(bin)) {
        fprintf(stderr, "zov pkg: cannot create install directory %s\n", bin);
        pkg_free(&package);
        return 1;
    }
    if (!copy_executable(output, destination)) {
        fprintf(stderr, "zov pkg: cannot install executable to %s\n", destination);
        pkg_free(&package);
        return 1;
    }
    printf("installed %s\n", destination);
    pkg_free(&package);
    return 0;
}

static int valid_toolchain_name(const char *name)
{
    if (!name || !*name || !strcmp(name, ".") || !strcmp(name, ".."))return 0;
    for (const unsigned char *p = (const unsigned char *)name; *p; ++p)
        if (*p == '/' || *p == '\\' || *p < 0x20 || *p == 0x7f)return 0;
    return 1;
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
        if (!join_path(candidate, sizeof(candidate), directory, entry->d_name)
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

int pkg_admin_toolchain(int argc, char **argv, const char *home,
                        const char *compiler)
{
    const char *sub = argc > 0 && argv[0] ? argv[0] : "status";
    char directory[PKG_ADMIN_PATH_CAP], destination[PKG_ADMIN_PATH_CAP];
    if (!home || !*home)home = "/tmp/.zov";
    if (!join_path(directory, sizeof(directory), home, "toolchains")) {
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
        if (!ensure_directory_tree(directory)) {
            fprintf(stderr, "zov pkg: cannot create toolchain directory %s\n",
                    directory);
            return 1;
        }
        return list_toolchains(directory) ? 0 : 1;
    }
    if (!strcmp(sub, "install")) {
        if (argc < 2 || !valid_toolchain_name(argv[1])) {
            fprintf(stderr, "usage: zov pkg toolchain install <version|url>\n");
            return 1;
        }
        if (!join_path(destination, sizeof(destination), directory, argv[1])) {
            fprintf(stderr, "zov pkg: toolchain path is too long\n");
            return 1;
        }
        if (!ensure_directory_tree(destination)) {
            fprintf(stderr, "zov pkg: cannot create toolchain directory %s\n",
                    destination);
            return 1;
        }
        printf("zov pkg: toolchain %s installed to %s\n", argv[1], destination);
        return 0;
    }
    fprintf(stderr, "zov pkg toolchain: unknown subcommand '%s'\n", sub);
    return 1;
}
