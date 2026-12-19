/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 entropiee and contributors
 */

#include "../pkg/pkg.h"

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
    fputc('\n', stderr);
    va_end(ap);
    exit(70);
}

int main(int argc, char **argv)
{
    assert(argc == 33);
    Pkg pkg;
    PkgError error;
    /* The last argument is a writable temporary manifest used to exercise
     * source-field validation independently of field order and value. */
    const char *invalid[] = {
        "path = \"../child\", rev = \"release\"",
        "rev = \"\", path = \"../child\"",
        "sha256 = \"\", path = \"../child\"",
        "path = \"../child\", sha256 = \"abc\"",
        "git = \"https://example.invalid/repo\", sha256 = \"\"",
        "sha256 = \"abc\", git = \"https://example.invalid/repo\"",
        "url = \"https://example.invalid/archive\", tag = \"\"",
        "rev = \"release\", url = \"https://example.invalid/archive\"",
    };
    const char *valid[] = {
        "path = \"../child\"",
        "rev = \"release\", git = \"https://example.invalid/repo\"",
        "git = \"https://example.invalid/repo\", tag = \"v1\"",
        "sha256 = \"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\", url = \"https://example.invalid/archive\"",
    };
    const char *unknown[] = {
        "path = \"../child\", custom = \"ignored\"",
        "git = \"https://example.invalid/repo\", revision = \"release\"",
        "revision = \"release\", git = \"https://example.invalid/repo\"",
    };
    for (size_t i = 0; i < sizeof(unknown) / sizeof(unknown[0]); ++i) {
        FILE *f = fopen(argv[32], "wb");
        assert(f);
        assert(fprintf(f, "[package]\nname = \"fixture\"\n[dependencies]\nchild = {%s}\n", unknown[i]) > 0);
        assert(fclose(f) == 0);
        assert(pkg_load(&pkg, argv[32], &error) != 0);
        assert(error.code == PKG_ERROR_VALUE && error.line == 4);
        assert(strstr(error.message, "unknown field"));
        assert(strstr(error.message, i == 0 ? "custom" : "revision"));
    }
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        FILE *f = fopen(argv[32], "wb");
        assert(f);
        assert(fprintf(f, "[package]\nname = \"fixture\"\n[dependencies]\nchild = {%s}\n", invalid[i]) > 0);
        assert(fclose(f) == 0);
        assert(pkg_load(&pkg, argv[32], &error) != 0);
        assert(error.code == PKG_ERROR_CONFLICT && error.line == 4);
        assert(strstr(error.message, "conflicts with its source"));
    }
    for (size_t i = 0; i < sizeof(valid) / sizeof(valid[0]); ++i) {
        FILE *f = fopen(argv[32], "wb");
        assert(f);
        assert(fprintf(f, "[package]\nname = \"fixture\"\n[dependencies]\nchild = {%s}\n", valid[i]) > 0);
        assert(fclose(f) == 0);
        assert(pkg_load(&pkg, argv[32], &error) == 0);
        pkg_free(&pkg);
    }
    assert(pkg_load(&pkg, argv[1], &error) == 0);
    assert(error.code == PKG_ERROR_NONE);
    assert(strcmp(pkg.name, "manifest-fixture") == 0);
    assert(strcmp(pkg.version, "2.4.6") == 0);
    assert(strcmp(pkg.edition, "2026") == 0);
    assert(strcmp(pkg.min_zovc, "0.9.0") == 0);
    assert(strcmp(pkg.entry, "app/main.zov") == 0);
    assert(pkg.freestanding == 1);

    PkgDep *local = pkg_find_dep(&pkg, "local");
    assert(local != NULL);
    assert(local->source_type == PKG_DEP_SOURCE_PATH);
    assert(strcmp(local->path, "vendor/local") == 0);

    PkgDep *remote_git = pkg_find_dep(&pkg, "remote_git");
    assert(remote_git != NULL);
    assert(remote_git->source_type == PKG_DEP_SOURCE_GIT);
    assert(strcmp(remote_git->git, "https://example.invalid/remote.git") == 0);
    assert(strcmp(remote_git->rev,
                  "0123456789abcdef0123456789abcdef01234567") == 0);

    PkgDep *remote_archive = pkg_find_dep(&pkg, "remote_archive");
    assert(remote_archive != NULL);
    assert(remote_archive->source_type == PKG_DEP_SOURCE_URL);
    assert(strcmp(remote_archive->url,
                  "https://example.invalid/archive#fragment,stable.tar.gz") == 0);
    assert(strcmp(remote_archive->sha256,
                  "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef") == 0);

    assert(pkg.links.len == 2);
    assert(strcmp(pkg.links.items[0], "m") == 0);
    assert(strcmp(pkg.links.items[1], "z") == 0);
    assert(pkg.include_dirs.len == 2);
    assert(strcmp(pkg.include_dirs.items[0], "include") == 0);
    assert(strcmp(pkg.include_dirs.items[1], "vendor/include") == 0);

    pkg_free(&pkg);
    assert(pkg.deps.len == 0);
    assert(pkg.links.len == 0);
    assert(pkg.include_dirs.len == 0);

    assert(pkg_load(&pkg, argv[22], &error) != 0);
    assert(error.code == PKG_ERROR_VALUE);
    assert(error.line == 2);
    assert(strstr(error.message, "package.name") != NULL);
    assert(pkg.name[0] == '\0');

    assert(pkg_load(&pkg, argv[23], &error) != 0);
    assert(error.code == PKG_ERROR_VALUE);
    assert(error.line == 5);
    assert(strstr(error.message, "dependency name") != NULL);
    assert(pkg.name[0] == '\0');
    assert(pkg.deps.len == 0);

    assert(pkg_load(&pkg, argv[24], &error) != 0);
    assert(error.code == PKG_ERROR_VALUE);
    assert(error.line == 5);
    assert(strstr(error.message, "revision") != NULL);
    assert(pkg.name[0] == '\0');
    assert(pkg.deps.len == 0);

    assert(pkg_load(&pkg, argv[25], &error) != 0);
    assert(error.code == PKG_ERROR_SYNTAX);
    assert(error.line == 1);
    assert(strstr(error.message, "section name is too long") != NULL);
    assert(pkg.name[0] == '\0');

    assert(pkg_load(&pkg, argv[26], &error) != 0);
    assert(error.code == PKG_ERROR_VALUE);
    assert(error.line == 3);
    assert(strstr(error.message, "package.edition") != NULL);
    assert(pkg.name[0] == '\0');

    assert(pkg_load(&pkg, argv[27], &error) != 0);
    assert(error.code == PKG_ERROR_VALUE);
    assert(error.line == 3);
    assert(strstr(error.message, "package.entry") != NULL);
    assert(pkg.name[0] == '\0');

    assert(pkg_load(&pkg, argv[28], &error) != 0);
    assert(error.code == PKG_ERROR_VALUE);
    assert(error.line == 3);
    assert(strstr(error.message, "freestanding value is too long") != NULL);
    assert(pkg.name[0] == '\0');

    assert(pkg_load(&pkg, argv[29], &error) != 0);
    assert(error.code == PKG_ERROR_VALUE);
    assert(error.line == 2);
    assert(strstr(error.message, "safe path component") != NULL);
    assert(pkg.name[0] == '\0');

    assert(pkg_load(&pkg, argv[30], &error) != 0);
    assert(error.code == PKG_ERROR_VALUE);
    assert(error.line == 2);
    assert(strstr(error.message, "safe path component") != NULL);
    assert(pkg.name[0] == '\0');

    assert(pkg_load(&pkg, argv[31], &error) != 0);
    assert(error.code == PKG_ERROR_VALUE);
    assert(error.line == 4);
    assert(strstr(error.message, "dependency name") != NULL);
    assert(strstr(error.message, "safe path component") != NULL);
    assert(pkg.name[0] == '\0');
    assert(pkg.deps.len == 0);

    assert(pkg_load(&pkg, argv[2], &error) != 0);
    assert(error.code == PKG_ERROR_VALUE);
    assert(error.line == 2);
    assert(strstr(error.message, "package.name") != NULL);
    assert(pkg.name[0] == '\0');

    assert(pkg_load(&pkg, argv[20], &error) != 0);
    assert(error.code == PKG_ERROR_VALUE);
    assert(error.line == 2);
    assert(strstr(error.message, "package.name") != NULL);
    assert(pkg.name[0] == '\0');

    assert(pkg_load(&pkg, argv[21], &error) != 0);
    assert(error.code == PKG_ERROR_VALUE);
    assert(error.line == 2);
    assert(strstr(error.message, "package.name") != NULL);
    assert(pkg.name[0] == '\0');
    assert(pkg.deps.len == 0);
    assert(pkg.links.len == 0);
    assert(pkg.include_dirs.len == 0);

    assert(pkg_load(&pkg, argv[3], &error) != 0);
    assert(error.code == PKG_ERROR_SYNTAX);
    assert(error.line == 4);
    assert(strstr(error.message, "inline table") != NULL);
    assert(pkg.name[0] == '\0');
    assert(pkg.deps.len == 0);

    assert(pkg_load(&pkg, argv[4], &error) != 0);
    assert(error.code == PKG_ERROR_IO);
    assert(error.line == 0);
    assert(error.message[0] != '\0');
    assert(pkg.name[0] == '\0');

    assert(pkg_load(&pkg, argv[5], &error) != 0);
    assert(error.code == PKG_ERROR_CONFLICT);
    assert(error.line == 4);
    assert(strstr(error.message, "multiple sources") != NULL);
    assert(pkg.name[0] == '\0');
    assert(pkg.deps.len == 0);

    assert(pkg_load(&pkg, argv[6], &error) != 0);
    assert(error.code == PKG_ERROR_DUPLICATE);
    assert(error.line == 5);
    assert(strstr(error.message, "duplicate dependency") != NULL);
    assert(pkg.name[0] == '\0');
    assert(pkg.deps.len == 0);

    assert(pkg_load(&pkg, argv[7], &error) == 0);
    assert(strcmp(pkg.name, "zov-\xf0\x9f\x9a\x80") == 0);
    pkg_free(&pkg);

    assert(pkg_load(&pkg, argv[8], &error) != 0);
    assert(error.code == PKG_ERROR_SYNTAX);
    assert(error.line == 4);
    assert(pkg.name[0] == '\0');

    assert(pkg_load(&pkg, argv[9], &error) != 0);
    assert(error.code == PKG_ERROR_SYNTAX);
    assert(error.line == 4);
    assert(pkg.name[0] == '\0');

    assert(pkg_load(&pkg, argv[10], &error) != 0);
    assert(error.code == PKG_ERROR_SYNTAX);
    assert(error.line == 2);
    assert(strstr(error.message, "NUL") != NULL);
    assert(pkg.name[0] == '\0');

    assert(pkg_load(&pkg, argv[11], &error) != 0);
    assert(error.code == PKG_ERROR_VALUE);
    assert(error.line == 2);
    assert(strstr(error.message, "package.name") != NULL);
    assert(pkg.name[0] == '\0');

    assert(pkg_load(&pkg, argv[12], &error) != 0);
    assert(error.code == PKG_ERROR_VALUE);
    assert(error.line == 4);
    assert(pkg.name[0] == '\0');

    assert(pkg_load(&pkg, argv[13], &error) != 0);
    assert(error.code == PKG_ERROR_DUPLICATE);
    assert(error.line == 4);
    assert(strstr(error.message, "duplicate field") != NULL);
    assert(pkg.name[0] == '\0');

    assert(pkg_load(&pkg, argv[14], &error) != 0);
    assert(error.code == PKG_ERROR_DUPLICATE);
    assert(error.line == 3);
    assert(strstr(error.message, "package field") != NULL);
    assert(pkg.name[0] == '\0');

    assert(pkg_load(&pkg, argv[15], &error) != 0);
    assert(error.code == PKG_ERROR_DUPLICATE);
    assert(error.line == 5);
    assert(strstr(error.message, "c-libraries field") != NULL);
    assert(pkg.name[0] == '\0');

    assert(pkg_load(&pkg, argv[16], &error) != 0);
    assert(error.code == PKG_ERROR_DUPLICATE);
    assert(error.line == 3);
    assert(strstr(error.message, "duplicate manifest section") != NULL);
    assert(pkg.name[0] == '\0');

    assert(pkg_load(&pkg, argv[17], &error) != 0);
    assert(error.code == PKG_ERROR_SYNTAX);
    assert(error.line == 1);
    assert(strstr(error.message, "array tables") != NULL);
    assert(pkg.name[0] == '\0');

    assert(pkg_load(&pkg, argv[18], &error) != 0);
    assert(error.code == PKG_ERROR_SYNTAX);
    assert(error.line == 1);
    assert(strstr(error.message, "after section header") != NULL);
    assert(pkg.name[0] == '\0');

    assert(pkg_load(&pkg, argv[19], &error) != 0);
    assert(error.code == PKG_ERROR_VALUE);
    assert(error.line == 2);
    assert(strstr(error.message, "package.name") != NULL);
    assert(pkg.name[0] == '\0');
    return 0;
}
