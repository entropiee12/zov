/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 entropiee and contributors
 */

#include "pkg.h"
#include "platform.h"

#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void fatal(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    exit(2);
}

static void path_join(char *dst, size_t cap, const char *base,
                      const char *relative)
{
    int n = snprintf(dst, cap, "%s/%s", base, relative);
    assert(n >= 0 && (size_t)n < cap);
}

static PkgLockEntry *find_entry(PkgLock *lock, const char *id)
{
    for (size_t i = 0; i < lock->packages.len; i++)
        if (strcmp(lock->packages.items[i].id, id) == 0)
            return &lock->packages.items[i];
    return NULL;
}

static void expect_entry(PkgLock *lock, const char *id, const char *parent,
                         const char *name, const char *path,
                         const char *version)
{
    PkgLockEntry *entry = find_entry(lock, id);
    assert(entry != NULL);
    assert(strcmp(entry->parent_id, parent) == 0);
    assert(strcmp(entry->name, name) == 0);
    assert(strcmp(entry->path, path) == 0);
    assert(strcmp(entry->version, version) == 0);
    assert(entry->source_type == PKG_DEP_SOURCE_PATH);
}

static void test_nested_paths(const char *fixtures)
{
    char manifest[1024], expected_dir[1024], requested_dir[1024];
    PkgLock lock = {0};
    PkgError error;
    path_join(manifest, sizeof(manifest), fixtures,
              "nested/root/zov.toml");
    assert(pkg_resolve(manifest, NULL, NULL, &lock, &error) == 0);
    assert(error.code == PKG_ERROR_NONE);
    assert(lock.schema_version == 1);
    assert(lock.packages.len == 8);
    expect_entry(&lock, "root/alpha", "root", "alpha", "vendor/alpha",
                 "0.1.0");
    expect_entry(&lock, "root/alpha/common", "root/alpha", "common",
                 "../../common", "0.3.0");
    expect_entry(&lock, "root/alpha/common/leaf", "root/alpha/common",
                 "leaf", "../leaf", "0.4.0");
    expect_entry(&lock, "root/alpha/same", "root/alpha", "same", "../two",
                 "2.0.0");
    expect_entry(&lock, "root/beta", "root", "beta", "vendor/beta",
                 "0.2.0");
    expect_entry(&lock, "root/beta/common", "root/beta", "common",
                 "../../common", "0.3.0");
    expect_entry(&lock, "root/beta/common/leaf", "root/beta/common", "leaf",
                 "../leaf", "0.4.0");
    expect_entry(&lock, "root/same", "root", "same", "vendor/one", "1.0.0");
    path_join(requested_dir, sizeof(requested_dir), fixtures,
              "nested/root/vendor/alpha");
    assert(zov_realpath(requested_dir, expected_dir) != NULL);
    assert(strcmp(find_entry(&lock, "root/alpha")->resolved_dir,
                  expected_dir) == 0);
    path_join(requested_dir, sizeof(requested_dir), fixtures,
              "nested/root/common");
    assert(zov_realpath(requested_dir, expected_dir) != NULL);
    assert(strcmp(find_entry(&lock, "root/alpha/common")->resolved_dir,
                  expected_dir) == 0);
    assert(pkg_lock_validate_compiler_aliases(&lock, &error) != 0);
    assert(error.code == PKG_ERROR_CONFLICT);
    assert(strstr(error.message, "dependency alias 'same'") != NULL);
    assert(strstr(error.message, "root/alpha/same") != NULL);
    assert(strstr(error.message, "root/same") != NULL);
    pkg_lock_free(&lock);
}

static void expect_empty_failure(const char *manifest, PkgErrorCode code,
                                 const char *message)
{
    PkgLock lock = {0};
    PkgError error;
    assert(pkg_resolve(manifest, NULL, NULL, &lock, &error) != 0);
    if (error.code != code)
        fprintf(stderr, "expected resolver error %d, got %d: %s\n", code,
                error.code, error.message);
    assert(error.code == code);
    assert(strstr(error.message, message) != NULL);
    assert(lock.schema_version == 0);
    assert(lock.packages.len == 0);
    pkg_lock_free(&lock);
}

static void test_failures(const char *fixtures)
{
    char manifest[1024];
    path_join(manifest, sizeof(manifest), fixtures, "cycle/root/zov.toml");
    expect_empty_failure(manifest, PKG_ERROR_CONFLICT, "cycle");
    path_join(manifest, sizeof(manifest), fixtures, "invalid/root/zov.toml");
    PkgLock lock = {0};
    PkgError error;
    assert(pkg_resolve(manifest, NULL, NULL, &lock, &error) != 0);
    assert(error.code == PKG_ERROR_VALUE);
    assert(error.line == 2);
    assert(strstr(error.message, "package.name") != NULL);
    assert(lock.packages.len == 0);
    pkg_lock_free(&lock);
    path_join(manifest, sizeof(manifest), fixtures, "missing/root/zov.toml");
    expect_empty_failure(manifest, PKG_ERROR_IO, "path dependency");
    path_join(manifest, sizeof(manifest), fixtures,
              "empty_git/root/zov.toml");
    expect_empty_failure(manifest, PKG_ERROR_VALUE, "nonempty repository URL");
    path_join(manifest, sizeof(manifest), fixtures,
              "empty_url/root/zov.toml");
    expect_empty_failure(manifest, PKG_ERROR_VALUE, "nonempty URL");
}

typedef struct FetchState {
    const char *materialized_dir;
    const char *expected_declaring_dir;
    int calls;
    int fail;
} FetchState;

static int fetch_fixture(const PkgDep *dependency, const char *parent_id,
                         const char *dependency_id, const char *declaring_dir,
                         char *package_dir, size_t package_dir_cap,
                         char *commit, size_t commit_cap, void *context,
                         PkgError *error)
{
    FetchState *state = context;
    state->calls++;
    assert(strcmp(parent_id, "root") == 0);
    const char *expected_id = dependency->source_type == PKG_DEP_SOURCE_GIT
                              ? "root/gitdep"
                              : !strcmp(dependency->name, "url_dep")
                                ? "root/url_dep" : "root/bad_url";
    assert(strcmp(dependency_id, expected_id) == 0);
    if (!strcmp(dependency->name, "url_dep"))
        assert(strcmp(dependency->url,
                      "HTTPS://fixture-user:fixture-pass@example.invalid/releases/archive.tgz?token=fixture-query-secret#fixture-fragment-secret") == 0);
    if (!strcmp(dependency->name, "bad_url"))
        assert(strcmp(dependency->url,
                      "hTtps:/broken-user:broken-pass@example.invalid/pkg.tgz?token=malformed-query-secret#malformed-fragment-secret") == 0);
    assert(strcmp(declaring_dir, state->expected_declaring_dir) == 0);
    if (state->fail) {
        error->code = PKG_ERROR_IO;
        snprintf(error->message, sizeof(error->message), "fixture fetch failed");
        return -1;
    }
    int n = snprintf(package_dir, package_dir_cap, "%s",
                     state->materialized_dir);
    assert(n >= 0 && (size_t)n < package_dir_cap);
    if (dependency->source_type == PKG_DEP_SOURCE_GIT) {
        n = snprintf(commit, commit_cap,
                     "0123456789abcdef0123456789abcdef01234567");
        assert(n >= 0 && (size_t)n < commit_cap);
    }
    return 0;
}

static void test_remote_fetch(const char *fixtures)
{
    char manifest[1024], root_dir[1024], materialized[1024];
    PkgLock lock = {0};
    PkgError error;
    FetchState state;
    path_join(manifest, sizeof(manifest), fixtures, "remote/root/zov.toml");
    path_join(root_dir, sizeof(root_dir), fixtures, "remote/root");
    path_join(materialized, sizeof(materialized), fixtures,
              "remote/materialized");
    state.materialized_dir = materialized;
    state.expected_declaring_dir = root_dir;
    state.calls = 0;
    state.fail = 0;
    assert(pkg_resolve(manifest, fetch_fixture, &state, &lock, &error) == 0);
    assert(state.calls == 3);
    assert(lock.packages.len == 3);
    PkgLockEntry *git = find_entry(&lock, "root/gitdep");
    PkgLockEntry *url = find_entry(&lock, "root/url_dep");
    assert(git && git->source_type == PKG_DEP_SOURCE_GIT);
    assert(strcmp(git->commit,
                  "0123456789abcdef0123456789abcdef01234567") == 0);
    assert(strcmp(git->git, "https://example.invalid/repo.git") == 0);
    assert(strcmp(git->rev, "v1") == 0);
    assert(strcmp(git->resolved_dir, materialized) == 0);
    assert(url && url->source_type == PKG_DEP_SOURCE_URL);
    assert(strcmp(url->sha256,
                  "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855") == 0);
    assert(strcmp(url->url, "HTTPS://example.invalid/releases/archive.tgz") == 0);
    assert(strcmp(url->resolved_dir, materialized) == 0);
    PkgLockEntry *bad_url = find_entry(&lock, "root/bad_url");
    assert(bad_url && strcmp(bad_url->url, "redacted-url") == 0);
    char serialized_path[1024];
    assert(snprintf(serialized_path, sizeof(serialized_path),
                    "%s/remote/url-redaction.lock", fixtures)
           < (int)sizeof(serialized_path));
    /* Exercise the persistence boundary even when callers construct a raw
     * lock entry directly instead of going through pkg_resolve(). */
    strcpy(url->url,
           "https://direct-user:direct-pass@example.invalid/archive.tgz?token=direct-query-secret#direct-fragment-secret");
    strcpy(bad_url->url,
           "hTtps:/malformed-user:malformed-pass@example.invalid/archive.tgz?token=direct-malformed-secret");
    assert(pkg_lock_write_atomic(&lock, serialized_path, &error) == 0);
    FILE *serialized = fopen(serialized_path, "rb");
    assert(serialized != NULL);
    char contents[8192];
    size_t contents_len = fread(contents, 1, sizeof(contents) - 1, serialized);
    assert(!ferror(serialized));
    assert(fclose(serialized) == 0);
    contents[contents_len] = '\0';
    assert(!strstr(contents, "fixture-user"));
    assert(!strstr(contents, "fixture-pass"));
    assert(!strstr(contents, "fixture-query-secret"));
    assert(!strstr(contents, "fixture-fragment-secret"));
    assert(!strstr(contents, "broken-user"));
    assert(!strstr(contents, "broken-pass"));
    assert(!strstr(contents, "malformed-query-secret"));
    assert(!strstr(contents, "malformed-fragment-secret"));
    assert(!strstr(contents, "direct-user"));
    assert(!strstr(contents, "direct-pass"));
    assert(!strstr(contents, "direct-query-secret"));
    assert(!strstr(contents, "direct-fragment-secret"));
    assert(!strstr(contents, "malformed-user"));
    assert(!strstr(contents, "malformed-pass"));
    assert(!strstr(contents, "direct-malformed-secret"));
    assert(remove(serialized_path) == 0);
    pkg_lock_free(&lock);

    PkgLock no_fetch_lock = {0};
    assert(pkg_resolve(manifest, NULL, NULL, &no_fetch_lock, &error) != 0);
    assert(error.code == PKG_ERROR_IO);
    assert(strstr(error.message, "fetch adapter") != NULL);
    assert(no_fetch_lock.packages.len == 0);
    pkg_lock_free(&no_fetch_lock);

    state.calls = 0;
    state.fail = 1;
    assert(pkg_resolve(manifest, fetch_fixture, &state, &lock, &error) != 0);
    assert(error.code == PKG_ERROR_IO);
    assert(strstr(error.message, "fixture fetch failed") != NULL);
    assert(lock.packages.len == 0);
    pkg_lock_free(&lock);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    char dir[32];
    zov_path_dirname("/zov.toml", dir, sizeof(dir));
    assert(strcmp(dir, "/") == 0);
#ifdef _WIN32
    zov_path_dirname("C:\\zov.toml", dir, sizeof(dir));
    assert(strcmp(dir, "C:\\") == 0);
#endif
    test_nested_paths(argv[1]);
    test_failures(argv[1]);
    test_remote_fetch(argv[1]);
    return 0;
}
