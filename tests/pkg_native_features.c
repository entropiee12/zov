/* SPDX-License-Identifier: GPL-3.0-only */
#include <curl/curl.h>
#include <git2.h>

#include <assert.h>
#include <stdio.h>

int main(void)
{
    const curl_version_info_data *curl_info;
    assert(git_libgit2_init() >= 0);
    assert((git_libgit2_features() & GIT_FEATURE_HTTPS) != 0);
    assert(curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK);
    curl_info = curl_version_info(CURLVERSION_NOW);
    assert(curl_info != NULL);
    assert((curl_info->features & CURL_VERSION_SSL) != 0);
    printf("native TLS support: libgit2 HTTPS; libcurl %s\n",
           curl_info->ssl_version ? curl_info->ssl_version : "enabled");
    curl_global_cleanup();
    git_libgit2_shutdown();
    return 0;
}
