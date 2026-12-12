/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 entropiee and contributors
 */

#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "init_add.h"
#include "pkg.h"
#include "../include/zov_version.h"
#include "../lib/std/zov_compat.h"

#include <ctype.h>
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
#define PKG_INIT_FILE_CAP (4u * 1024u * 1024u)

/* Implemented by cli.c; the native add command uses the same resolver and
 * canonical lock writer as explicit fetch. */
int pkg_native_fetch_lock(int argc, char **argv);

typedef struct PkgAddLock {
    int fd;
#ifdef _WIN32
    HANDLE handle;
    OVERLAPPED overlapped;
#endif
} PkgAddLock;

static int manifest_is_regular(const char *path)
{
#ifdef _WIN32
    DWORD attributes = GetFileAttributesA(path);
    return attributes != INVALID_FILE_ATTRIBUTES
           && !(attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
#else
    struct stat st;
    return lstat(path, &st) == 0 && S_ISREG(st.st_mode);
#endif
}

/* Serialize native add operations across processes. The OS releases the
 * advisory lock when its descriptor closes, including after a crash. Keep the
 * sidecar in the system temporary directory so project contents stay clean.
 * Content comparisons also detect many edits from tools that do not honor this
 * lock, but those comparisons are best-effort against non-cooperating writers. */
static int acquire_pkg_add_lock(PkgAddLock *lock)
{
    char cwd[PKG_INIT_PATH_CAP];
    const char *temp_dir;
    char lock_path[PKG_INIT_PATH_CAP];
    unsigned long long hash = 14695981039346656037ULL;
#ifdef _WIN32
    if (!_getcwd(cwd, sizeof(cwd)))return 0;
    temp_dir = getenv("TEMP");
    if (!temp_dir || !*temp_dir)temp_dir = ".";
#else
    if (!getcwd(cwd, sizeof(cwd)))return 0;
    temp_dir = getenv("TMPDIR");
    if (!temp_dir || !*temp_dir)temp_dir = "/tmp";
#endif
    for (const unsigned char *p = (const unsigned char *)cwd; *p; ++p) {
        hash ^= *p;
        hash *= 1099511628211ULL;
    }
    int n = snprintf(lock_path, sizeof(lock_path), "%s/zov-pkg-add-%016llx.lock",
                     temp_dir, hash);
    if (n < 0 || (size_t)n >= sizeof(lock_path))return 0;
#ifdef _WIN32
    lock->fd = _open(lock_path, _O_CREAT | _O_RDWR | _O_BINARY,
                     _S_IREAD | _S_IWRITE);
#else
    lock->fd = open(lock_path, O_CREAT | O_RDWR, 0600);
#endif
    if (lock->fd < 0)return 0;
#ifdef _WIN32
    lock->handle = (HANDLE)_get_osfhandle(lock->fd);
    memset(&lock->overlapped, 0, sizeof(lock->overlapped));
    if (lock->handle == INVALID_HANDLE_VALUE
        || !LockFileEx(lock->handle, LOCKFILE_EXCLUSIVE_LOCK, 0,
                       MAXDWORD, MAXDWORD, &lock->overlapped)) {
        _close(lock->fd);
        lock->fd = -1;
        return 0;
    }
#else
    struct flock request;
    memset(&request, 0, sizeof(request));
    request.l_type = F_WRLCK;
    request.l_whence = SEEK_SET;
    while (fcntl(lock->fd, F_SETLKW, &request) != 0) {
        if (errno == EINTR)continue;
        close(lock->fd);
        lock->fd = -1;
        return 0;
    }
#endif
    return 1;
}

static void release_pkg_add_lock(PkgAddLock *lock)
{
    if (!lock || lock->fd < 0)return;
#ifdef _WIN32
    (void)UnlockFileEx(lock->handle, 0, MAXDWORD, MAXDWORD,
                       &lock->overlapped);
    (void)_close(lock->fd);
#else
    struct flock request;
    memset(&request, 0, sizeof(request));
    request.l_type = F_UNLCK;
    request.l_whence = SEEK_SET;
    (void)fcntl(lock->fd, F_SETLK, &request);
    (void)close(lock->fd);
#endif
    lock->fd = -1;
}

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

static int valid_package_name_char(unsigned char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
           || (c >= '0' && c <= '9') || c == '-' || c == '_';
}

static void package_name_from_dir(const char *dir, char name[128])
{
    char path[512];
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
        char cwd[512];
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

static int init_package(const char *dir)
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

static int read_manifest(char **content, size_t *length)
{
    FILE *f = fopen("zov.toml", "rb");
    if (!f)return 0;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return 0; }
    long size = ftell(f);
    if (size < 0 || (unsigned long)size > PKG_INIT_FILE_CAP
        || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return 0; }
    char *data = malloc((size_t)size + 1);
    if (!data) { fclose(f); return 0; }
    size_t got = fread(data, 1, (size_t)size, f);
    int ok = got == (size_t)size && !ferror(f);
    if (fclose(f) != 0)ok = 0;
    if (!ok) { free(data); return 0; }
    data[got] = '\0';
    *content = data;
    *length = got;
    return 1;
}

static int safe_value(const char *value)
{
    if (!value || !*value)return 0;
    for (const unsigned char *p = (const unsigned char *)value; *p; ++p)
        if (*p < 0x20 || *p == 0x7f)return 0;
    return 1;
}

static int append_toml_string(char *out, size_t cap, size_t *used,
                              const char *value)
{
    for (const unsigned char *p = (const unsigned char *)value; *p; ++p) {
        const char *escape = NULL;
        if (*p == '"')escape = "\\\"";
        else if (*p == '\\')escape = "\\\\";
        if (escape) {
            if (*used + 2 >= cap)return 0;
            out[(*used)++] = escape[0];
            out[(*used)++] = escape[1];
        } else {
            if (*used + 1 >= cap)return 0;
            out[(*used)++] = (char)*p;
        }
    }
    out[*used] = '\0';
    return 1;
}

/* Find the end of the last dependency table's meaningful content. Appending
 * here keeps every subsequent TOML section in its original scope and leaves
 * trailing blank/comment lines in place. The manifest has already passed the
 * parser before this helper is called. */
static int dependencies_insert_offset(const char *text, size_t length,
                                      size_t *offset, int *found)
{
    size_t line_start = 0, content_end = 0;
    int in_dependencies = 0;
    *found = 0;
    while (line_start < length) {
        size_t line_end = line_start;
        while (line_end < length && text[line_end] != '\n')line_end++;
        size_t trimmed_start = line_start, trimmed_end = line_end;
        while (trimmed_start < trimmed_end
               && (text[trimmed_start] == ' ' || text[trimmed_start] == '\t'))
            trimmed_start++;
        /* pkg_load strips TOML comments before parsing section headers.
         * Valid section names here contain no strings, so a '#' starts a
         * trailing comment. */
        size_t comment = trimmed_start;
        while (comment < trimmed_end && text[comment] != '#')comment++;
        if (comment < trimmed_end)trimmed_end = comment;
        while (trimmed_end > trimmed_start
               && (text[trimmed_end - 1] == ' ' || text[trimmed_end - 1] == '\t'
                   || text[trimmed_end - 1] == '\r'))
            trimmed_end--;
        int header = trimmed_end > trimmed_start + 1
                     && text[trimmed_start] == '['
                     && memchr(text + trimmed_start + 1, ']',
                               trimmed_end - trimmed_start - 1) != NULL;
        if (header) {
            size_t close = trimmed_start + 1;
            while (close < trimmed_end && text[close] != ']')close++;
            if (in_dependencies) {
                *offset = content_end;
                in_dependencies = 0;
            }
            if (close == trimmed_end - 1
                && close - trimmed_start == sizeof("[dependencies]") - 2
                && memcmp(text + trimmed_start, "[dependencies]",
                          sizeof("[dependencies]") - 1) == 0) {
                *found = 1;
                in_dependencies = 1;
                content_end = line_end < length ? line_end + 1 : line_end;
            }
        } else if (in_dependencies) {
            size_t first = trimmed_start;
            while (first < trimmed_end
                   && (text[first] == ' ' || text[first] == '\t'))first++;
            if (first < trimmed_end && text[first] != '#')
                content_end = line_end < length ? line_end + 1 : line_end;
        }
        line_start = line_end < length ? line_end + 1 : length;
    }
    if (in_dependencies)*offset = content_end;
    return 1;
}

static int current_file_matches(const char *path, const char *expected,
                                size_t expected_length)
{
    FILE *f = fopen(path, "rb");
    if (!f)return 0;
    unsigned char buffer[8192];
    size_t total = 0;
    int matches = 1;
    while (total < expected_length) {
        size_t want = expected_length - total;
        if (want > sizeof(buffer))want = sizeof(buffer);
        size_t got = fread(buffer, 1, want, f);
        if (got != want || memcmp(buffer, expected + total, got) != 0) {
            matches = 0;
            break;
        }
        total += got;
    }
    if (matches && fgetc(f) != EOF)matches = 0;
    if (ferror(f))matches = 0;
    if (fclose(f) != 0)matches = 0;
    return matches;
}

static int atomic_write(const char *path, const char *data, size_t length,
                        const char *expected, size_t expected_length)
{
    char temp[PKG_INIT_PATH_CAP];
    int n = snprintf(temp, sizeof(temp), "%s.tmp-XXXXXX", path);
    if (n < 0 || (size_t)n >= sizeof(temp))return 0;
    if (!manifest_is_regular(path))return 0;
    struct stat original;
    int had_original = stat(path, &original) == 0;
    if (!had_original && errno != ENOENT)return 0;
    if (!current_file_matches(path, expected, expected_length))return 0;
    int fd = zov_mkstemp(temp);
    if (fd < 0)return 0;
#ifdef _WIN32
    if (had_original && _chmod(temp, original.st_mode) != 0) {
#else
    if (had_original && fchmod(fd, original.st_mode & 07777) != 0) {
#endif
        zov_close(fd);
        zov_unlink(temp);
        return 0;
    }
#ifdef _WIN32
    FILE *f = _fdopen(fd, "wb");
#else
    FILE *f = fdopen(fd, "wb");
#endif
    if (!f) { zov_close(fd); zov_unlink(temp); return 0; }
    int ok = fwrite(data, 1, length, f) == length && fflush(f) == 0;
    if (fclose(f) != 0)ok = 0;
    if (ok && zov_rename(temp, path) == 0)return 1;
    (void)zov_unlink(temp);
    return 0;
}

static int add_dependency(int argc, char **argv)
{
    const char *name = argc >= 3 ? argv[2] : "";
    const char *git = NULL, *rev = NULL, *url = NULL, *sha = NULL, *path = NULL;
    char *old = NULL, *entry = NULL, *combined = NULL;
    size_t old_len = 0, entry_cap, combined_len, insert_at = 0;
    int has_dependencies = 0;
    Pkg pkg;
    PkgError parse_error;
    int parse_ok = 0, rc = 1;
    PkgAddLock add_lock;
    memset(&add_lock, 0, sizeof(add_lock));
    add_lock.fd = -1;
    if (argc < 3) {
        fprintf(stderr, "usage: zov pkg add <name> [--git <url> --rev <rev>] [--url <url> --sha256 <hex>] [--path <dir>]\n");
        return 1;
    }
    if (!*name)return error("dependency name must not be empty");
    if (strlen(name) >= sizeof(((PkgDep *)0)->name))
        return error("dependency name is too long");
    for (const unsigned char *p = (const unsigned char *)name; *p; ++p)
        if (!valid_package_name_char(*p))return error("dependency name may contain only letters, digits, '-' and '_'");
    for (int i = 3; i < argc; ++i) {
        const char **slot = NULL;
        if (!strcmp(argv[i], "--git"))slot = &git;
        else if (!strcmp(argv[i], "--rev"))slot = &rev;
        else if (!strcmp(argv[i], "--url"))slot = &url;
        else if (!strcmp(argv[i], "--sha256"))slot = &sha;
        else if (!strcmp(argv[i], "--path"))slot = &path;
        else return error("unknown zov pkg add option");
        if (i + 1 >= argc || argv[i + 1][0] == '-')return error("missing value for zov pkg add option");
        if (*slot)return error("duplicate zov pkg add option");
        *slot = argv[++i];
        if (!safe_value(*slot))return error("dependency source value is empty or contains control characters");
    }
    if ((git != NULL) + (url != NULL) + (path != NULL) != 1)
        return error("must specify exactly one of --git, --url, or --path");
    if (rev && !git)return error("--rev requires --git");
    if (sha && !url)return error("--sha256 requires --url");
    if (url && !sha)return error("--sha256 is required with --url");
    if (!acquire_pkg_add_lock(&add_lock))
        return error("cannot acquire the package manifest update lock");
    if (!manifest_is_regular("zov.toml")) {
        error("zov.toml must be a regular file; symlinks and directories are unsupported");
        goto done;
    }
    if (!read_manifest(&old, &old_len)) {
        error(errno == ENOENT ? "no zov.toml found in current directory" : "cannot read zov.toml");
        goto done;
    }
    if (pkg_load(&pkg, "zov.toml", &parse_error) != 0) {
        fprintf(stderr, "zov pkg: error: cannot add dependency: %s\n", parse_error.message);
        goto done;
    }
    parse_ok = 1;
    if (pkg_find_dep(&pkg, name)) {
        error("dependency already exists in zov.toml");
        goto done;
    }
    entry_cap = strlen(name) + strlen(git ? git : url ? url : path) +
                (rev ? strlen(rev) : 0) + (sha ? strlen(sha) : 0) + 160;
    entry = calloc(entry_cap, 1);
    if (!entry) { error("out of memory"); goto done; }
    size_t used = 0;
    int n = snprintf(entry, entry_cap, "%s = { ", name);
    if (n < 0 || (size_t)n >= entry_cap) { error("dependency entry is too long"); goto done; }
    used = (size_t)n;
    const char *key = git ? "git" : url ? "url" : "path";
    const char *value = git ? git : url ? url : path;
    n = snprintf(entry + used, entry_cap - used, "%s = \"", key);
    if (n < 0 || (size_t)n >= entry_cap - used) { error("dependency entry is too long"); goto done; }
    used += (size_t)n;
    if (!append_toml_string(entry, entry_cap, &used, value)) { error("dependency value is too long"); goto done; }
    if (rev) {
        n = snprintf(entry + used, entry_cap - used, "\", rev = \"");
        if (n < 0 || (size_t)n >= entry_cap - used) { error("dependency entry is too long"); goto done; }
        used += (size_t)n;
        if (!append_toml_string(entry, entry_cap, &used, rev)) { error("dependency revision is too long"); goto done; }
    }
    if (sha) {
        n = snprintf(entry + used, entry_cap - used, "\", sha256 = \"");
        if (n < 0 || (size_t)n >= entry_cap - used) { error("dependency entry is too long"); goto done; }
        used += (size_t)n;
        if (!append_toml_string(entry, entry_cap, &used, sha)) { error("dependency digest is too long"); goto done; }
    }
    n = snprintf(entry + used, entry_cap - used, "\" }\n");
    if (n < 0 || (size_t)n >= entry_cap - used) { error("dependency entry is too long"); goto done; }
    used += (size_t)n;
    dependencies_insert_offset(old, old_len, &insert_at, &has_dependencies);
    size_t extra = has_dependencies ? 1 : 17;
    if (used > PKG_INIT_FILE_CAP - extra
        || old_len > PKG_INIT_FILE_CAP - used - extra) {
        error("zov.toml is too large to update safely");
        goto done;
    }
    combined_len = old_len + used + extra;
    combined = malloc(combined_len + 1);
    if (!combined) { error("out of memory"); goto done; }
    size_t at = 0;
    if (has_dependencies) {
        if (insert_at)memcpy(combined, old, insert_at);
        at = insert_at;
        if (at && combined[at - 1] != '\n')combined[at++] = '\n';
        memcpy(combined + at, entry, used);
        at += used;
        memcpy(combined + at, old + insert_at, old_len - insert_at);
        at += old_len - insert_at;
    } else {
        memcpy(combined, old, old_len);
        at = old_len;
        if (at && combined[at - 1] != '\n')combined[at++] = '\n';
        memcpy(combined + at, "\n[dependencies]\n", 16);
        at += 16;
        memcpy(combined + at, entry, used);
        at += used;
    }
    combined[at] = '\0';
    combined_len = at;
    if (!atomic_write("zov.toml", combined, combined_len, old, old_len)) {
        error("cannot atomically update zov.toml");
        goto done;
    }
    {
        char *fetch_argv[] = { (char *)"zov", (char *)"fetch", NULL };
        int fetch_rc = pkg_native_fetch_lock(2, fetch_argv);
        if (fetch_rc != 0) {
            if (!current_file_matches("zov.toml", combined, combined_len))
                error("dependency fetch failed; zov.toml changed concurrently and was left untouched");
            else if (!atomic_write("zov.toml", old, old_len,
                                   combined, combined_len))
                error("dependency fetch failed and zov.toml could not be restored");
            goto done;
        }
    }
    printf("zov pkg: added dependency '%s' and updated zov.lock\n", name);
    rc = 0;
done:
    if (parse_ok)pkg_free(&pkg);
    free(combined);
    free(entry);
    free(old);
    release_pkg_add_lock(&add_lock);
    return rc;
}

int pkg_native_init_add(int argc, char **argv)
{
    if (argc < 2)return -1;
    if (!strcmp(argv[1], "init"))
        return init_package(argc >= 3 ? argv[2] : ".");
    if (!strcmp(argv[1], "add"))
        return add_dependency(argc, argv);
    return -1;
}
