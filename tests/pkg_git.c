/* SPDX-License-Identifier: GPL-3.0-only */
#include "../pkg/git.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    PkgDep dep;
    PkgError error;
    char package_dir[2048], manifest_path[2064], pinned_cache[2048];
    char commit[65], uppercase[65];
    FILE *manifest;

    assert(argc == 3);
    memset(&dep, 0, sizeof(dep));
    dep.source_type = PKG_DEP_SOURCE_GIT;
    assert(snprintf(dep.git, sizeof(dep.git), "%s", argv[1]) < (int)sizeof(dep.git));
    assert(snprintf(dep.rev, sizeof(dep.rev), "feature") < (int)sizeof(dep.rev));

    assert(pkg_git_fetch(&dep, argv[2], NULL, 0, package_dir,
                         sizeof(package_dir), commit, sizeof(commit), &error) == 0);
    assert(strlen(commit) == 40 || strlen(commit) == 64);
    assert(strspn(commit, "0123456789abcdef") == strlen(commit));
    assert(snprintf(manifest_path, sizeof(manifest_path), "%s/zov.toml",
                    package_dir) < (int)sizeof(manifest_path));
    manifest = fopen(manifest_path, "rb");
    assert(manifest != NULL);
    assert(fclose(manifest) == 0);

    memcpy(uppercase, commit, strlen(commit) + 1);
    for (size_t i = 0; uppercase[i]; ++i)
        if (uppercase[i] >= 'a' && uppercase[i] <= 'f')
            uppercase[i] = (char)(uppercase[i] - 'a' + 'A');
    assert(snprintf(pinned_cache, sizeof(pinned_cache), "%s-uppercase",
                    argv[2]) < (int)sizeof(pinned_cache));
    assert(pkg_git_fetch(&dep, pinned_cache, uppercase, 0, package_dir,
                         sizeof(package_dir), commit, sizeof(commit), &error) == 0);
    assert(strspn(commit, "0123456789abcdef") == strlen(commit));
    assert(pkg_git_fetch(&dep, argv[2], uppercase, 1, package_dir,
                         sizeof(package_dir), commit, sizeof(commit), &error) == 0);
    assert(strspn(commit, "0123456789abcdef") == strlen(commit));

    assert(pkg_git_fetch(&dep, argv[2], NULL, 1, package_dir,
                         sizeof(package_dir), commit, sizeof(commit), &error) < 0);
    assert(error.code == PKG_ERROR_VALUE);
    puts("pkg Git adapter tests passed");
    return 0;
}
