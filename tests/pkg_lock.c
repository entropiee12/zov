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
    assert(argc == 7);
    memset(&lock, 0, sizeof(lock));
    lock.schema_version = 1;
    PkgLockEntry path;
    memset(&path, 0, sizeof(path));
    strcpy(path.id, "root/local");
    strcpy(path.parent_id, "root");
    strcpy(path.name, "local");
    path.source_type = PKG_DEP_SOURCE_PATH;
    strcpy(path.path, "../vendor/local");
    strcpy(path.resolved_dir, "/tmp/transient-package-directory");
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
    assert(loaded.packages.items[0].resolved_dir[0] == '\0');
    assert(strcmp(loaded.packages.items[1].commit, git.commit) == 0);
    assert(strcmp(loaded.packages.items[1].version, git.version) == 0);
    assert(strcmp(loaded.packages.items[1].parent_id, "root/local") == 0);
    pkg_lock_free(&loaded);

    PkgLock direct = {0};
    direct.schema_version = 1;
    PkgLockEntry url_entry;
    memset(&url_entry, 0, sizeof(url_entry));
    strcpy(url_entry.id, "root/direct_url");
    strcpy(url_entry.parent_id, "root");
    strcpy(url_entry.name, "direct_url");
    url_entry.source_type = PKG_DEP_SOURCE_URL;
    strcpy(url_entry.resolved_dir,
           "/transient/path-must-not-persist");
    strcpy(url_entry.url,
           "HTTPS://direct-user:direct-pass@example.invalid/pkg.tgz?token=direct-query-secret#direct-fragment-secret");
    strcpy(url_entry.sha256,
           "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    da_push(&direct.packages, url_entry);
    PkgLockEntry malformed_entry;
    memset(&malformed_entry, 0, sizeof(malformed_entry));
    strcpy(malformed_entry.id, "root/malformed_url");
    strcpy(malformed_entry.parent_id, "root");
    strcpy(malformed_entry.name, "malformed_url");
    malformed_entry.source_type = PKG_DEP_SOURCE_URL;
    strcpy(malformed_entry.url,
           "HtTpS:/bad-user:bad-pass@example.invalid/pkg?token=bad-query-secret");
    strcpy(malformed_entry.sha256,
           "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    da_push(&direct.packages, malformed_entry);
    assert(pkg_lock_write_atomic(&direct, argv[1], &error) == 0);
    f = fopen(argv[1], "rb");
    assert(f != NULL);
    char serialized[8192];
    size_t serialized_len = fread(serialized, 1, sizeof(serialized) - 1, f);
    assert(!ferror(f));
    assert(fclose(f) == 0);
    serialized[serialized_len] = '\0';
    assert(!strstr(serialized, "resolved_dir"));
    assert(!strstr(serialized, "transient/path-must-not-persist"));
    assert(strstr(serialized, "HTTPS://example.invalid/pkg.tgz") != NULL);
    assert(strstr(serialized, "redacted-url") != NULL);
    assert(!strstr(serialized, "direct-user"));
    assert(!strstr(serialized, "direct-pass"));
    assert(!strstr(serialized, "direct-query-secret"));
    assert(!strstr(serialized, "direct-fragment-secret"));
    assert(!strstr(serialized, "bad-user"));
    assert(!strstr(serialized, "bad-pass"));
    assert(!strstr(serialized, "bad-query-secret"));
    pkg_lock_free(&direct);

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

    static const char *const invalid_source_fields[] = {
        "lock_version = 1\n[[package]]\nid = \"x\"\nparent_id = \"root\"\n"
        "name = \"x\"\nsource = \"path\"\npath = \"../x\"\n"
        "commit = \"0123456789abcdef0123456789abcdef01234567\"\n",
        "lock_version = 1\n[[package]]\nid = \"x\"\nparent_id = \"root\"\n"
        "name = \"x\"\nsource = \"git\"\ngit = \"https://example.invalid/x.git\"\n"
        "commit = \"0123456789abcdef0123456789abcdef01234567\"\n"
        "sha256 = \"e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855\"\n",
        "lock_version = 1\n[[package]]\nid = \"x\"\nparent_id = \"root\"\n"
        "name = \"x\"\nsource = \"url\"\nurl = \"https://example.invalid/x.tgz\"\n"
        "sha256 = \"e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855\"\n"
        "rev = \"v1\"\n",
        "lock_version = 1\n[[package]]\nid = \"x\"\nparent_id = \"root\"\n"
        "name = \"x\"\nsource = \"path\"\npath = \"../x\"\n"
        "checksum = \"deadbeef\"\n",
    };
    for (size_t i = 0; i < sizeof(invalid_source_fields)
         / sizeof(invalid_source_fields[0]); ++i) {
        f = fopen(argv[5], "wb");
        assert(f != NULL);
        fputs(invalid_source_fields[i], f);
        assert(fclose(f) == 0);
        memset(&loaded, 0, sizeof(loaded));
        assert(pkg_lock_load(&loaded, argv[5], &error) != 0);
        assert(error.code == PKG_ERROR_VALUE);
        assert(loaded.packages.len == 0);
        pkg_lock_free(&loaded);
    }

    PkgLock invalid_writer = {0};
    invalid_writer.schema_version = 1;
    PkgLockEntry invalid_path;
    memset(&invalid_path, 0, sizeof(invalid_path));
    strcpy(invalid_path.id, "root/x");
    strcpy(invalid_path.parent_id, "root");
    strcpy(invalid_path.name, "x");
    invalid_path.source_type = PKG_DEP_SOURCE_PATH;
    strcpy(invalid_path.path, "../x");
    strcpy(invalid_path.commit,
           "0123456789abcdef0123456789abcdef01234567");
    da_push(&invalid_writer.packages, invalid_path);
    f = fopen(argv[5], "wb");
    assert(f != NULL);
    fputs("existing lock must survive validation failure\n", f);
    assert(fclose(f) == 0);
    assert(pkg_lock_write_atomic(&invalid_writer, argv[5], &error) != 0);
    assert(error.code == PKG_ERROR_VALUE);
    f = fopen(argv[5], "rb");
    assert(f != NULL);
    char sentinel[80];
    assert(fgets(sentinel, sizeof(sentinel), f) != NULL);
    assert(fclose(f) == 0);
    assert(strcmp(sentinel,
                  "existing lock must survive validation failure\n") == 0);
    pkg_lock_free(&invalid_writer);

    char target_marker[1024];
    assert(snprintf(target_marker, sizeof(target_marker), "%s/sentinel",
                    argv[6]) < (int)sizeof(target_marker));
    f = fopen(target_marker, "wb");
    assert(f != NULL);
    fputs("existing directory target must survive rename failure\n", f);
    assert(fclose(f) == 0);
    PkgLock rename_lock = {0};
    rename_lock.schema_version = 1;
    PkgLockEntry rename_entry;
    memset(&rename_entry, 0, sizeof(rename_entry));
    strcpy(rename_entry.id, "root/rename");
    strcpy(rename_entry.parent_id, "root");
    strcpy(rename_entry.name, "rename");
    rename_entry.source_type = PKG_DEP_SOURCE_PATH;
    strcpy(rename_entry.path, "vendor/rename");
    da_push(&rename_lock.packages, rename_entry);
    assert(pkg_lock_write_atomic(&rename_lock, argv[6], &error) != 0);
    assert(error.code == PKG_ERROR_IO);
    f = fopen(target_marker, "rb");
    assert(f != NULL);
    assert(fgets(sentinel, sizeof(sentinel), f) != NULL);
    assert(fclose(f) == 0);
    assert(strcmp(sentinel,
                  "existing directory target must survive rename failure\n") == 0);
    pkg_lock_free(&rename_lock);

    f = fopen(argv[5], "wb");
    assert(f != NULL);
    fputs("lock_version = 1\n"
          "[[package]]\nid = \"root/a\"\nparent_id = \"root/b\"\n"
          "name = \"a\"\nsource = \"path\"\npath = \"a\"\n"
          "[[package]]\nid = \"root/b\"\nparent_id = \"root/a\"\n"
          "name = \"b\"\nsource = \"path\"\npath = \"b\"\n", f);
    assert(fclose(f) == 0);
    assert(pkg_lock_load(&loaded, argv[5], &error) != 0);
    assert(error.code == PKG_ERROR_VALUE);
    assert(strstr(error.message, "cycle in lock package parents") != NULL);
    assert(loaded.packages.len == 0);
    pkg_lock_free(&loaded);
    return 0;
}
