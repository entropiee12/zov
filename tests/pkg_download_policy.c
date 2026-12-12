/* SPDX-License-Identifier: GPL-3.0-only */
#include "../pkg/download.h"

#include <assert.h>
#include <stdio.h>

int main(int argc, char **argv)
{
    char cached_path[1024];
    PkgError error;
    const char *hash =
        "0000000000000000000000000000000000000000000000000000000000000000";

    assert(argc == 3);
    assert(pkg_download_verified(argv[1], hash, argv[2], cached_path,
                                 sizeof(cached_path), &error) < 0);
    assert(error.code != PKG_ERROR_NONE);
    puts("pkg download protocol policy tests passed");
    return 0;
}
