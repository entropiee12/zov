/* SPDX-License-Identifier: GPL-3.0-only */
#define _POSIX_C_SOURCE 200809L
#include "../pkg/init_add.h"
#include "../pkg/pkg.h"
#include "../include/zov_version.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#include <io.h>
#include <process.h>
#define test_mkdir(path, mode) _mkdir(path)
#define test_chdir _chdir
#define test_unlink _unlink
#define test_rmdir _rmdir
#define test_chmod _chmod
#define test_getpid _getpid
#else
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#define test_mkdir mkdir
#define test_chdir chdir
#define test_unlink unlink
#define test_rmdir rmdir
#define test_chmod chmod
#define test_getpid getpid
#endif

static int fetch_calls;
static int fetch_status;
static int mutate_manifest_on_fetch_failure;
#ifndef _WIN32
static int hold_fetch_for_lock_test;
#endif
static int write_text(const char *path, const char *text);

static int read_text(const char *path, char *out, size_t cap)
{
    /* Manifests are text: normalize Windows CRLF before comparing expected
       LF content in this fixture. */
    FILE *f = fopen(path, "r");
    if (!f)return 0;
    size_t n = fread(out, 1, cap - 1, f);
    int ok = !ferror(f);
    if (fclose(f) != 0)ok = 0;
    if (!ok)return 0;
    out[n] = '\0';
    return 1;
}

int pkg_load(Pkg *pkg, const char *path, PkgError *error)
{
    char data[8192];
    (void)error;
    memset(pkg, 0, sizeof(*pkg));
    if (!read_text(path, data, sizeof(data)))return -1;
    char *line = strtok(data, "\n");
    while (line) {
        char *eq = strstr(line, " = { ");
        if (eq) {
            PkgDep dep;
            size_t n = (size_t)(eq - line);
            if (n < sizeof(dep.name)) {
                memset(&dep, 0, sizeof(dep));
                memcpy(dep.name, line, n);
                PkgDep *items = realloc(pkg->deps.items,
                    (pkg->deps.len + 1) * sizeof(*items));
                if (!items)return -1;
                pkg->deps.items = items;
                pkg->deps.items[pkg->deps.len++] = dep;
            }
        }
        line = strtok(NULL, "\n");
    }
    return 0;
}

PkgDep *pkg_find_dep(Pkg *pkg, const char *name)
{
    for (size_t i = 0; i < pkg->deps.len; ++i)
        if (!strcmp(pkg->deps.items[i].name, name))return &pkg->deps.items[i];
    return NULL;
}

void pkg_free(Pkg *pkg)
{
    free(pkg->deps.items);
    memset(pkg, 0, sizeof(*pkg));
}

int pkg_native_fetch_lock(int argc, char **argv)
{
    char data[8192];
    if (argc != 2 || strcmp(argv[1], "fetch") || !read_text("zov.toml", data, sizeof(data)))
        return 1;
    fetch_calls++;
    if (fetch_calls == 1 && !strstr(data, "dep = { path = \"vendor/lib\" }"))return 1;
    if (fetch_calls == 2 && !strstr(data, "faildep = { path = \"vendor/fail\" }"))return 1;
    if (fetch_calls == 3 && !strstr(data, "racedep = { path = \"vendor/race\" }"))return 1;
    if (fetch_calls == 4 && !strstr(data, "newdep = { path = \"vendor/new\" }"))return 1;
    if (fetch_status && mutate_manifest_on_fetch_failure
        && !write_text("zov.toml", "[package]\nname = \"concurrent\"\n"))return 1;
#ifndef _WIN32
    if (hold_fetch_for_lock_test) {
        struct timespec delay = { 0, 10000000L };
        if (!write_text("fetch-started", "yes\n"))return 1;
        while (access("release-fetch", F_OK) != 0)nanosleep(&delay, NULL);
    }
#endif
    return fetch_status;
}

static int write_text(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");
    if (!f)return 0;
    size_t n = strlen(text);
    int ok = fwrite(text, 1, n, f) == n && fclose(f) == 0;
    return ok;
}

int main(int argc, char **argv)
{
    char data[8192], before[8192];
    if (argc != 2 || test_chdir(argv[1]) != 0)return 1;

    char *init_argv[] = { (char *)"zov", (char *)"init", (char *)"demo" };
    if (pkg_native_init_add(3, init_argv) != 0)return 2;
    if (!read_text("demo/zov.toml", data, sizeof(data))
        || !strstr(data, "name = \"demo\"\n")
        || !strstr(data, "zovc = \"" ZOV_VERSION_STRING "\""))return 3;
    if (!read_text("demo/src/main.zov", data, sizeof(data))
        || !strstr(data, "hello from demo"))return 4;
    if (!write_text("demo/zov.toml", "preserve\n"))return 5;
    if (pkg_native_init_add(3, init_argv) != 0
        || !read_text("demo/zov.toml", data, sizeof(data))
        || strcmp(data, "preserve\n"))return 6;

    if (test_mkdir("bad-toml", 0700) != 0
        || test_mkdir("bad-toml/zov.toml", 0700) != 0)return 20;
    char *bad_toml_argv[] = { (char *)"zov", (char *)"init", (char *)"bad-toml" };
    if (pkg_native_init_add(3, bad_toml_argv) == 0)return 21;
    if (!write_text("target-manifest", "external file\n")
        || test_mkdir("bad-link", 0700) != 0)return 28;
#ifndef _WIN32
    if (symlink("../target-manifest", "bad-link/zov.toml") != 0)return 28;
    char *bad_link_argv[] = { (char *)"zov", (char *)"init", (char *)"bad-link" };
    struct stat link_stat;
    if (pkg_native_init_add(3, bad_link_argv) == 0
        || lstat("bad-link/zov.toml", &link_stat) != 0
        || !S_ISLNK(link_stat.st_mode)
        || !read_text("target-manifest", data, sizeof(data))
        || strcmp(data, "external file\n"))return 29;
    if (test_mkdir("add-link", 0700) != 0
        || !write_text("add-target.toml",
            "[package]\nname = \"external\"\nversion = \"1.0.0\"\n")
        || symlink("../add-target.toml", "add-link/zov.toml") != 0)return 30;
    if (test_chdir("add-link") != 0)return 31;
    char *symlink_add_argv[] = { (char *)"zov", (char *)"add", (char *)"blocked",
                                 (char *)"--path", (char *)"vendor/blocked" };
    int prior_fetch_calls = fetch_calls;
    if (pkg_native_init_add(5, symlink_add_argv) == 0
        || fetch_calls != prior_fetch_calls
        || lstat("zov.toml", &link_stat) != 0 || !S_ISLNK(link_stat.st_mode)
        || test_chdir("..") != 0
        || !read_text("add-target.toml", data, sizeof(data))
        || strcmp(data, "[package]\nname = \"external\"\nversion = \"1.0.0\"\n"))return 32;
#else
    puts("SKIP: init symlink-preservation regression unavailable on Windows");
#endif
    if (test_mkdir("bad-main", 0700) != 0
        || test_mkdir("bad-main/src", 0700) != 0
        || test_mkdir("bad-main/src/main.zov", 0700) != 0)return 22;
    char *bad_main_argv[] = { (char *)"zov", (char *)"init", (char *)"bad-main" };
    if (pkg_native_init_add(3, bad_main_argv) == 0)return 23;

    if (!write_text("zov.toml", "[package]\nname = \"root\"\nversion = \"1.0.0\"\n"))return 7;
    char *add_argv[] = { (char *)"zov", (char *)"add", (char *)"dep",
                         (char *)"--path", (char *)"vendor/lib" };
    fetch_status = 0;
    if (pkg_native_init_add(5, add_argv) != 0 || fetch_calls != 1)return 8;
    if (!read_text("zov.toml", data, sizeof(data))
        || !strstr(data, "[dependencies]\ndep = { path = \"vendor/lib\" }\n"))return 9;
    strcpy(before, data);
    if (pkg_native_init_add(5, add_argv) == 0 || fetch_calls != 1)return 10;
    if (!read_text("zov.toml", data, sizeof(data)) || strcmp(before, data))return 11;

    char *fail_argv[] = { (char *)"zov", (char *)"add", (char *)"faildep",
                          (char *)"--path", (char *)"vendor/fail" };
    fetch_status = 1;
    if (pkg_native_init_add(5, fail_argv) == 0 || fetch_calls != 2)return 12;
    if (!read_text("zov.toml", data, sizeof(data)) || strcmp(before, data))return 13;

    char *race_argv[] = { (char *)"zov", (char *)"add", (char *)"racedep",
                          (char *)"--path", (char *)"vendor/race" };
    mutate_manifest_on_fetch_failure = 1;
    fetch_status = 1;
    if (pkg_native_init_add(5, race_argv) == 0 || fetch_calls != 3)return 24;
    if (!read_text("zov.toml", data, sizeof(data))
        || strcmp(data, "[package]\nname = \"concurrent\"\n"))return 25;
    mutate_manifest_on_fetch_failure = 0;

    if (!write_text("zov.toml",
        "[package]\nname = \"root\"\nversion = \"1.0.0\"\n"
        "[dependencies] # dependency table\nexisting = { path = \"vendor/existing\" }\n"
        "\n# keep this comment with the following table\n[c-libraries] # link table\nlinks = [\"m\"]\n"))return 14;
    char *existing_argv[] = { (char *)"zov", (char *)"add", (char *)"newdep",
                              (char *)"--path", (char *)"vendor/new" };
    fetch_status = 0;
    if (test_chmod("zov.toml", 0644) != 0)return 26;
    if (pkg_native_init_add(5, existing_argv) != 0 || fetch_calls != 4)return 15;
    struct stat manifest_stat;
    if (stat("zov.toml", &manifest_stat) != 0)return 27;
#ifdef _WIN32
    if (!(manifest_stat.st_mode & _S_IWRITE))return 27;
#else
    if ((manifest_stat.st_mode & 0777) != 0644)return 27;
#endif
    if (!read_text("zov.toml", data, sizeof(data)))return 16;
    char *newdep_pos = strstr(data, "newdep = { path = \"vendor/new\" }");
    char *comment_pos = strstr(data, "# keep this comment");
    char *clibs_pos = strstr(data, "[c-libraries]");
    char *first_deps = strstr(data, "[dependencies]");
    if (!newdep_pos || !comment_pos || !clibs_pos || !first_deps
        || !(first_deps < newdep_pos && newdep_pos < comment_pos && comment_pos < clibs_pos)
        || strstr(first_deps + 1, "[dependencies]"))return 17;
    if (!strstr(data, "existing = { path = \"vendor/existing\" }")
        || !strstr(data, "links = [\"m\"]"))return 18;

#ifndef _WIN32
    char *first_lock_argv[] = { (char *)"zov", (char *)"add", (char *)"firstdep",
                                (char *)"--path", (char *)"vendor/first" };
    char *second_lock_argv[] = { (char *)"zov", (char *)"add", (char *)"seconddep",
                                 (char *)"--path", (char *)"vendor/second" };
    hold_fetch_for_lock_test = 1;
    pid_t first = fork();
    if (first < 0)return 33;
    if (first == 0)_exit(pkg_native_init_add(5, first_lock_argv));
    struct timespec short_delay = { 0, 10000000L };
    int started = 0;
    for (int attempt = 0; attempt < 200; ++attempt) {
        if (access("fetch-started", F_OK) == 0) { started = 1; break; }
        nanosleep(&short_delay, NULL);
    }
    hold_fetch_for_lock_test = 0;
    if (!started) {
        (void)write_text("release-fetch", "release\n");
        (void)waitpid(first, NULL, 0);
        return 34;
    }
    pid_t second = fork();
    if (second < 0) {
        (void)write_text("release-fetch", "release\n");
        (void)waitpid(first, NULL, 0);
        return 35;
    }
    if (second == 0)_exit(pkg_native_init_add(5, second_lock_argv));
    nanosleep(&short_delay, NULL);
    int second_status = 0;
    int early = waitpid(second, &second_status, WNOHANG) != 0;
    (void)write_text("release-fetch", "release\n");
    int first_status = 0;
    if (waitpid(first, &first_status, 0) != first
        || waitpid(second, &second_status, 0) != second
        || early || !WIFEXITED(first_status) || WEXITSTATUS(first_status) != 0
        || !WIFEXITED(second_status) || WEXITSTATUS(second_status) != 0)return 36;
    if (!read_text("zov.toml", data, sizeof(data))
        || !strstr(data, "firstdep = { path = \"vendor/first\" }")
        || !strstr(data, "seconddep = { path = \"vendor/second\" }"))return 37;
#else
    puts("SKIP: concurrent add serialization regression unavailable on Windows fixture");
#endif

    if (pkg_native_init_add(3, (char *[]){ (char *)"zov", (char *)"other", (char *)"" }) != -1)return 19;
    puts("native package init/add tests passed");
    return 0;
}
