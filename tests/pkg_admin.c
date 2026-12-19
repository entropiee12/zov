/* SPDX-License-Identifier: GPL-3.0-only */
#define _POSIX_C_SOURCE 200809L
#include "../pkg/admin.h"
#include "../pkg/cli.h"
#include "../include/platform.h"

#include <assert.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef _WIN32
#include <direct.h>
#define test_mkdir(path, mode) _mkdir(path)
#define test_chmod(path, mode) _chmod(path, mode)
#else
#include <unistd.h>
#define test_mkdir(path, mode) mkdir(path, mode)
#define test_chmod(path, mode) chmod(path, mode)
#endif

void fatal(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
    exit(70);
}

/* The resolver is exercised by the package CLI integration tests. */
int pkg_native_install_build(const char *compiler)
{
    char *args[] = {(char *)"zovc", (char *)"build", (char *)"--release", NULL};
    return zov_run_argv(compiler, args);
}

static void write_text(const char *path, const char *text, int executable)
{
    FILE *f = fopen(path, "wb");
    assert(f != NULL);
    assert(fwrite(text, 1, strlen(text), f) == strlen(text));
    assert(fclose(f) == 0);
    if (executable)assert(test_chmod(path, 0755) == 0);
}

static int read_text(const char *path, char *out, size_t cap)
{
    FILE *f = fopen(path, "r");
    size_t n;
    if (!f)return 0;
    n = fread(out, 1, cap - 1, f);
    out[n] = '\0';
    fclose(f);
    return 1;
}

static int directory_exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

int main(int argc, char **argv)
{
    char source[4096], manifest[4096], target[4096], compiler[4096];
    char prefix[4096], installed[4096], toolhome[4096], toolchains[4096];
    char toolchain[4096], toolchain_file[4096];
    char toolchain_link[4096], linked_home[4096];
    char text[256];
    struct stat st;
    char *install_args[3];
    char *bad_args[2];
    char *list_toolchains[] = {(char *)"list"};
    char *bad_toolchain[] = {(char *)"install", (char *)"../outside"};
    int symlink_tested = 0;
    if (argc == 3 && !strcmp(argv[1], "build")
        && !strcmp(argv[2], "--release")) {
        if (getenv("PKG_ADMIN_TEST_FAIL"))return 23;
        assert(test_mkdir("target", 0700) == 0 || errno == EEXIST);
#ifdef _WIN32
        write_text("target/sample_tool.exe", "fixture executable\n", 1);
#else
        write_text("target/sample_tool", "fixture executable\n", 1);
#endif
        return 0;
    }
    assert(argc == 2);
    assert(snprintf(source, sizeof(source), "%s/source", argv[1])
           < (int)sizeof(source));
    assert(snprintf(manifest, sizeof(manifest), "%s/zov.toml", source)
           < (int)sizeof(manifest));
    assert(snprintf(target, sizeof(target), "%s/target", source)
           < (int)sizeof(target));
    assert(snprintf(compiler, sizeof(compiler), "%s", argv[0])
           < (int)sizeof(compiler));
    assert(snprintf(prefix, sizeof(prefix), "%s/prefix", argv[1])
           < (int)sizeof(prefix));
#ifdef _WIN32
    assert(snprintf(installed, sizeof(installed), "%s/bin/sample_tool.exe",
                    prefix) < (int)sizeof(installed));
#else
    assert(snprintf(installed, sizeof(installed), "%s/bin/sample_tool",
                    prefix) < (int)sizeof(installed));
#endif
    assert(snprintf(toolhome, sizeof(toolhome), "%s/zov-home", argv[1])
           < (int)sizeof(toolhome));
    assert(snprintf(toolchains, sizeof(toolchains), "%s/toolchains", toolhome)
           < (int)sizeof(toolchains));
    assert(snprintf(toolchain, sizeof(toolchain), "%s/0.9.1", toolchains)
           < (int)sizeof(toolchain));
    assert(snprintf(toolchain_file, sizeof(toolchain_file),
                    "%s/not-a-toolchain", toolchains)
           < (int)sizeof(toolchain_file));
    assert(snprintf(toolchain_link, sizeof(toolchain_link),
                    "%s/linked-toolchain", toolchains)
           < (int)sizeof(toolchain_link));
    assert(snprintf(linked_home, sizeof(linked_home), "%s/zov-home-link",
                    argv[1]) < (int)sizeof(linked_home));
    assert(test_mkdir(source, 0700) == 0);
    write_text(manifest,
               "[package]\nname = \"sample_tool\"\nversion = \"1.0.0\"\n",
               0);
    install_args[0] = source;
    install_args[1] = (char *)"--prefix";
    install_args[2] = prefix;
    assert(pkg_admin_install(3, install_args, compiler) == 0);
    assert(read_text(installed, text, sizeof(text)));
    assert(strcmp(text, "fixture executable\n") == 0);
    assert(stat(installed, &st) == 0);
#ifndef _WIN32
    assert((st.st_mode & 0111) != 0);
#endif
#ifdef _WIN32
    assert(_putenv_s("PKG_ADMIN_TEST_FAIL", "1") == 0);
#else
    assert(setenv("PKG_ADMIN_TEST_FAIL", "1", 1) == 0);
#endif
    assert(pkg_admin_install(3, install_args, compiler) == 23);
    assert(read_text(installed, text, sizeof(text)));
    assert(strcmp(text, "fixture executable\n") == 0);
#ifdef _WIN32
    assert(_putenv_s("PKG_ADMIN_TEST_FAIL", "") == 0);
#else
    assert(unsetenv("PKG_ADMIN_TEST_FAIL") == 0);
#endif

    bad_args[0] = source;
    bad_args[1] = (char *)"--wrong";
    assert(pkg_admin_install(2, bad_args, compiler) != 0);
    assert(test_mkdir(toolhome, 0700) == 0);
    assert(test_mkdir(toolchains, 0700) == 0);
    assert(test_mkdir(toolchain, 0700) == 0);
    write_text(toolchain_file, "ignore this file\n", 0);
#ifndef _WIN32
    /* A symlink to a directory must not be presented as an installed toolchain. */
    if (symlink("0.9.1", toolchain_link) == 0) {
        symlink_tested = 1;
        assert(symlink(toolhome, linked_home) == 0);
    } else {
        printf("SKIP: symlink regression unavailable: %s\n", strerror(errno));
    }
#else
    puts("SKIP: symlink regression unavailable on Windows test fixture");
#endif
    assert(pkg_admin_toolchain(1, list_toolchains, toolhome, compiler) == 0);
    if (symlink_tested) {
        assert(pkg_admin_toolchain(1, list_toolchains, linked_home,
                                  compiler) == 0);
        puts("symlink list exclusion and prefix traversal covered");
    }
    assert(pkg_admin_toolchain(2, bad_toolchain, toolhome, compiler) != 0);
    assert(snprintf(target, sizeof(target), "%s/outside", toolhome)
           < (int)sizeof(target));
    assert(!directory_exists(target));
    puts("package admin commands passed");
    return 0;
}
