/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 entropiee and contributors
 */

#include "../pkg/pkg.h"

#include <assert.h>
#include <stdarg.h>

void fatal(const char *fmt, ...)
{
    (void)fmt;
    abort();
}

int main(int argc, char **argv)
{
    PkgLock lock;
    PkgLock loaded;
    PkgError error;
    FILE *f;
    assert(argc == 6);
    memset(&lock, 0, sizeof(lock));
    lock.schema_version = 1;
    PkgLockEntry path;
    memset(&path, 0, sizeof(path));
    strcpy(path.id, "root/local");
    strcpy(path.parent_id, "root");
    strcpy(path.name, "local");
    path.source_type = PKG_DEP_SOURCE_PATH;
    strcpy(path.path, "../vendor/local");
    da_push(&lock.packages, path);
    PkgLockEntry git;
    memset(&git, 0, sizeof(git));
    strcpy(git.id, "root/local/gitdep");
    strcpy(git.parent_id, "root/local");
    strcpy(git.name, "gitdep");
    strcpy(git.version, "line\n\b\fbreak");
    git.source_type = PKG_DEP_SOURCE_GIT;
    strcpy(git.git, "https://example.invalid/repo.git");
    strcpy(git.rev, "v1");
    strcpy(git.commit, "0123456789abcdef0123456789abcdef01234567");
    da_push(&lock.packages, git);
    assert(pkg_lock_write_atomic(&lock, argv[1], &error) == 0);
    memset(&loaded, 0, sizeof(loaded));
    assert(pkg_lock_load(&loaded, argv[1], &error) == 0);
    assert(loaded.schema_version == 1 && loaded.packages.len == 2);
    assert(strcmp(loaded.packages.items[0].path, "../vendor/local") == 0);
    assert(strcmp(loaded.packages.items[1].commit, git.commit) == 0);
    assert(strcmp(loaded.packages.items[1].version, git.version) == 0);
    assert(strcmp(loaded.packages.items[1].parent_id, "root/local") == 0);
    pkg_lock_free(&loaded);

    f = fopen(argv[2], "wb");
    assert(f != NULL);
    fputs("[[package]]\nname = \"archive\"\nsource = \"url\"\n"
          "url = \"https://example.invalid/a.tgz\"\n"
          "sha256 = \"e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855\"\n"
          "\n[[package]]\nname = \"cache_dep\"\nsource = \"path\"\n"
          "path = \"/tmp/zov/cache/cache_dep\"\n",
          f);
    assert(fclose(f) == 0);
    assert(pkg_lock_load(&loaded, argv[2], &error) == 0);
    assert(loaded.schema_version == 0 && loaded.packages.len == 2);
    assert(loaded.packages.items[0].source_type == PKG_DEP_SOURCE_URL);
    assert(loaded.packages.items[1].path[0] == '\0');
    assert(strcmp(loaded.packages.items[1].legacy_cached_path,
                  "/tmp/zov/cache/cache_dep") == 0);
    pkg_lock_free(&loaded);

    f = fopen(argv[3], "wb");
    assert(f != NULL);
    fputs("[lock]\nname = \"old_path\"\nversion = \"0.1\"\n"
          "source = \"path:vendor/old_path\"\nchecksum = \"deadbeef\"\n"
          "\n[lock]\nname = \"old_git\"\nversion = \"0.2\"\n"
          "source = \"git:https://example.invalid/old.git@0123456789abcdef0123456789abcdef01234567\"\n",
          f);
    assert(fclose(f) == 0);
    assert(pkg_lock_load(&loaded, argv[3], &error) == 0);
    assert(loaded.schema_version == 0 && loaded.packages.len == 2);
    assert(strcmp(loaded.packages.items[0].legacy_cached_path, "vendor/old_path") == 0);
    assert(strcmp(loaded.packages.items[0].legacy_checksum, "deadbeef") == 0);
    assert(strcmp(loaded.packages.items[1].git,
                  "https://example.invalid/old.git") == 0);
    assert(strcmp(loaded.packages.items[1].rev,
                  "0123456789abcdef0123456789abcdef01234567") == 0);
    pkg_lock_free(&loaded);

    f = fopen(argv[4], "wb");
    assert(f != NULL);
    fputs("lock_version = 1\n[[package]]\nid = \"x\"\n"
          "parent_id = \"missing\"\nname = \"x\"\nsource = \"path\"\n"
          "path = \"../x\"\n", f);
    assert(fclose(f) == 0);
    assert(pkg_lock_load(&loaded, argv[4], &error) != 0);
    assert(error.code == PKG_ERROR_VALUE);
    assert(pkg_lock_write_atomic(&lock, argv[4], &error) == 0);
    pkg_lock_free(&lock);

    f = fopen(argv[5], "wb");
    assert(f != NULL);
    fputs("lock_version = 1\n[[package]]\nid = \"x\"\nid = \"y\"\n"
          "parent_id = \"root\"\nname = \"x\"\nsource = \"path\"\n"
          "path = \"../x\"\n", f);
    assert(fclose(f) == 0);
    assert(pkg_lock_load(&loaded, argv[5], &error) != 0);
    assert(error.code == PKG_ERROR_DUPLICATE);
    return 0;
}
