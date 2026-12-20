/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "download.h"
#include "integrity.h"
#include "../lib/std/zov_compat.h"
#include "platform.h"

#include <curl/curl.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifndef _WIN32
#include <unistd.h>
#include <fcntl.h>
#else
#include <io.h>
#include <fcntl.h>
#define unlink _unlink
#define close _close
#define fdopen _fdopen
#define fileno _fileno
#endif

#define PKG_DOWNLOAD_MAX_BYTES ((curl_off_t)1073741824)

typedef struct DownloadSink {
    FILE *file;
    PkgSha256 hash;
    curl_off_t bytes;
    int failed;
} DownloadSink;

typedef struct TextSink {
    char *text;
    size_t used;
    size_t cap;
    int failed;
} TextSink;

static void download_error(PkgError *e, PkgErrorCode code, const char *message)
{
    if (!e)return;
    memset(e, 0, sizeof(*e));
    e->code = code;
    snprintf(e->message, sizeof(e->message), "%s", message);
}

static int curl_option(CURL *curl, CURLoption option, long value,
                       PkgError *error)
{
    CURLcode cc = curl_easy_setopt(curl, option, value);
    if (cc == CURLE_OK)return 1;
    download_error(error, PKG_ERROR_IO, "cannot configure secure download request");
    return 0;
}

static int curl_option_result(CURLcode cc, PkgError *error)
{
    if (cc == CURLE_OK)return 1;
    download_error(error, PKG_ERROR_IO, "cannot configure secure download request");
    return 0;
}

#define curl_pointer_option(curl, option, value, error) \
    curl_option_result(curl_easy_setopt((curl), (option), (value)), (error))
#define curl_string_option(curl, option, value, error) \
    curl_option_result(curl_easy_setopt((curl), (option), (char *)(value)), \
                       (error))

static int curl_size_option(CURL *curl, CURLoption option, curl_off_t value,
                            PkgError *error)
{
    CURLcode cc = curl_easy_setopt(curl, option, value);
    if (cc == CURLE_OK)return 1;
    download_error(error, PKG_ERROR_IO, "cannot configure secure download request");
    return 0;
}

static int publish_verified_file(const char *temp_path, const char *final_path)
{
    return zov_fs_rename(temp_path, final_path) == 0;
}

static size_t receive_data(char *data, size_t size, size_t nmemb, void *context)
{
    DownloadSink *sink = (DownloadSink *)context;
    size_t n;
    if (size && nmemb > (size_t)-1 / size) { sink->failed = 1; return 0; }
    n = size * nmemb;
    if ((curl_off_t)n > PKG_DOWNLOAD_MAX_BYTES - sink->bytes) {
        sink->failed = 1;
        return 0;
    }
    if (n && fwrite(data, 1, n, sink->file) != n) { sink->failed = 1; return 0; }
    pkg_sha256_update(&sink->hash, data, n);
    sink->bytes += (curl_off_t)n;
    return n;
}

static size_t receive_text(char *data, size_t size, size_t nmemb,
                           void *context)
{
    TextSink *sink = (TextSink *)context;
    size_t n;
    if (size && nmemb > (size_t)-1 / size) {
        sink->failed = 1;
        return 0;
    }
    n = size * nmemb;
    if (n > sink->cap - sink->used - 1
        || (n && memchr(data, '\0', n))) {
        sink->failed = 1;
        return 0;
    }
    memcpy(sink->text + sink->used, data, n);
    sink->used += n;
    sink->text[sink->used] = '\0';
    return n;
}

int pkg_download_text(const char *url, char *text, size_t text_cap,
                      PkgError *error)
{
    enum { PKG_DOWNLOAD_TEXT_MAX = 1024 * 1024 };
    CURL *curl = NULL;
    CURLcode cc;
    TextSink sink;
    int result = -1;
    if (error)memset(error, 0, sizeof(*error));
    if (!url || !*url || !text || text_cap < 2
        || text_cap > PKG_DOWNLOAD_TEXT_MAX + 1u) {
        download_error(error, PKG_ERROR_VALUE,
                       "invalid text download arguments or size limit");
        return -1;
    }
    text[0] = '\0';
    memset(&sink, 0, sizeof(sink));
    sink.text = text;
    sink.cap = text_cap;
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
        download_error(error, PKG_ERROR_IO, "cannot initialize libcurl");
        return -1;
    }
    curl = curl_easy_init();
    if (!curl) {
        download_error(error, PKG_ERROR_MEMORY,
                       "cannot initialize libcurl request");
        return -1;
    }
    if (!curl_string_option(curl, CURLOPT_URL, url, error))goto done;
#if LIBCURL_VERSION_NUM >= 0x075500
#ifdef ZOV_PKG_TEST
    if (!curl_string_option(curl, CURLOPT_PROTOCOLS_STR, "https,file", error)
#else
    if (!curl_string_option(curl, CURLOPT_PROTOCOLS_STR, "https", error)
#endif
        || !curl_string_option(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https", error))
        goto done;
#else
    if (!curl_option(curl, CURLOPT_PROTOCOLS,
#ifdef ZOV_PKG_TEST
                     (long)(CURLPROTO_HTTPS | CURLPROTO_FILE), error)
#else
                     (long)CURLPROTO_HTTPS, error)
#endif
        || !curl_option(curl, CURLOPT_REDIR_PROTOCOLS,
                        (long)CURLPROTO_HTTPS, error))goto done;
#endif
    if (!curl_option(curl, CURLOPT_FOLLOWLOCATION, 1L, error)
        || !curl_option(curl, CURLOPT_MAXREDIRS, 10L, error)
        || !curl_option(curl, CURLOPT_SSL_VERIFYPEER, 1L, error)
        || !curl_option(curl, CURLOPT_SSL_VERIFYHOST, 2L, error)
        || !curl_option(curl, CURLOPT_FAILONERROR, 1L, error)
        || !curl_pointer_option(curl, CURLOPT_WRITEDATA, &sink, error)
        || !curl_size_option(curl, CURLOPT_MAXFILESIZE_LARGE,
                             (curl_off_t)(text_cap - 1), error)
        || !curl_string_option(curl, CURLOPT_USERAGENT,
                               "zov-package-toolchain/1", error))goto done;
    cc = curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, receive_text);
    if (cc != CURLE_OK) {
        download_error(error, PKG_ERROR_IO,
                       "cannot configure text download data handler");
        goto done;
    }
    cc = curl_easy_perform(curl);
    if (cc != CURLE_OK || sink.failed) {
        download_error(error, PKG_ERROR_IO,
                       sink.failed ? "downloaded text is invalid or exceeds size limit"
                                   : curl_easy_strerror(cc));
        goto done;
    }
    result = 0;
done:
    curl_easy_cleanup(curl);
    return result;
}

static int ensure_dir(const char *path)
{
    if (zov_mkdir(path, 0755) == 0)return 1;
    if (errno == EEXIST) {
        struct stat st;
        return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
    }
    return 0;
}

static void normalize_hash(const char *in, char out[65])
{
    size_t i;
    for (i = 0; i < 64; ++i) {
        char c = in[i];
        out[i] = c >= 'A' && c <= 'F' ? (char)(c - 'A' + 'a') : c;
    }
    out[64] = '\0';
}

static int has_https_scheme(const char *url)
{
    static const char scheme[] = "https://";
    if (!url)return 0;
    for (size_t i = 0; i < sizeof(scheme) - 1; ++i) {
        char c = url[i];
        if (!c)return 0;
        if (c >= 'A' && c <= 'Z')c = (char)(c + ('a' - 'A'));
        if (c != scheme[i])return 0;
    }
    return 1;
}

#ifdef ZOV_PKG_TEST
static int has_file_scheme(const char *url)
{
    static const char scheme[] = "file://";
    size_t i;
    if (!url)return 0;
    for (i = 0; i < sizeof(scheme) - 1; ++i) {
        char c = url[i];
        if (!c)return 0;
        if (c >= 'A' && c <= 'Z')c = (char)(c + ('a' - 'A'));
        if (c != scheme[i])return 0;
    }
    return 1;
}
#endif

static int download_verified(const char *url, const char *expected_sha256,
                             const char *cache_dir, char *cached_path,
                             size_t cached_path_cap, int https_only,
                             PkgError *error)
{
    char digest[65], final_path[4096], temp_path[4128];
    size_t dir_len;
    int fd = -1, result = -1;
    FILE *file = NULL;
    CURL *curl = NULL;
    CURLcode cc;
    DownloadSink sink;
    unsigned char bytes[32];
    char actual[65];
#if LIBCURL_VERSION_NUM >= 0x075500
    const char *protocols, *redirect_protocols;
#endif

    if (error)memset(error, 0, sizeof(*error));
    if (!url || !*url || !cache_dir || !*cache_dir || !cached_path
        || !cached_path_cap || !pkg_sha256_valid_hex(expected_sha256)) {
        download_error(error, PKG_ERROR_VALUE, "invalid download arguments or SHA-256");
        return -1;
    }
    if (https_only && !has_https_scheme(url)
#ifdef ZOV_PKG_TEST
        && !has_file_scheme(url)
#endif
        ) {
        download_error(error, PKG_ERROR_VALUE,
                       "verified toolchain downloads require an HTTPS URL");
        return -1;
    }
#if LIBCURL_VERSION_NUM >= 0x075500
    protocols = https_only ? "https" : "http,https";
    redirect_protocols = https_only ? "https" : "http,https";
#ifdef ZOV_PKG_TEST
    if (!https_only)protocols = "http,https,file";
    else if (has_file_scheme(url))protocols = "https,file";
#endif
#endif
    normalize_hash(expected_sha256, digest);
    dir_len = strlen(cache_dir);
    if (dir_len + 1 + 64 + 1 > sizeof(final_path)
        || dir_len + 1 + 64 + sizeof(".tmp-XXXXXX") > sizeof(temp_path)
        || dir_len + 1 + 64 + 1 > cached_path_cap) {
        download_error(error, PKG_ERROR_VALUE, "cache path is too long");
        return -1;
    }
    if (snprintf(final_path, sizeof(final_path), "%s/%s", cache_dir, digest) >= (int)sizeof(final_path)) {
        download_error(error, PKG_ERROR_VALUE, "cache path is too long");
        return -1;
    }
    if (pkg_sha256_file(final_path, actual) && strcmp(actual, digest) == 0) {
        strcpy(cached_path, final_path);
        return 0;
    }
    if (!ensure_dir(cache_dir)) {
        download_error(error, PKG_ERROR_IO, "cannot create download cache directory");
        return -1;
    }
    if (snprintf(temp_path, sizeof(temp_path), "%s/%s.tmp-XXXXXX", cache_dir, digest) >= (int)sizeof(temp_path)) {
        download_error(error, PKG_ERROR_VALUE, "temporary cache path is too long");
        return -1;
    }
    fd = zov_mkstemp(temp_path);
    if (fd < 0) {
        download_error(error, PKG_ERROR_IO, "cannot create download temporary file");
        return -1;
    }
#ifdef _WIN32
    if (_setmode(fd, _O_BINARY) == -1) {
        close(fd);
        zov_unlink(temp_path);
        download_error(error, PKG_ERROR_IO,
                       "cannot set download temporary file to binary mode");
        return -1;
    }
#endif
    file = fdopen(fd, "wb");
    if (!file) {
        close(fd); fd = -1;
        download_error(error, PKG_ERROR_IO, "cannot open download temporary stream");
        goto done;
    }
    fd = -1;
    memset(&sink, 0, sizeof(sink));
    sink.file = file;
    pkg_sha256_init(&sink.hash);
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
        download_error(error, PKG_ERROR_IO, "cannot initialize libcurl");
        goto done;
    }
    curl = curl_easy_init();
    if (!curl) {
        download_error(error, PKG_ERROR_MEMORY, "cannot initialize libcurl request");
        goto done;
    }
    if (!curl_string_option(curl, CURLOPT_URL, url, error))goto done;
#if LIBCURL_VERSION_NUM >= 0x075500
    if (!curl_string_option(curl, CURLOPT_PROTOCOLS_STR, protocols, error)
        || !curl_string_option(curl, CURLOPT_REDIR_PROTOCOLS_STR,
                               redirect_protocols, error))
        goto done;
#else
    long allowed_protocols = https_only ? (long)CURLPROTO_HTTPS
                                        : (long)(CURLPROTO_HTTP | CURLPROTO_HTTPS);
    long redirect_protocol_mask = https_only ? (long)CURLPROTO_HTTPS
                                             : (long)(CURLPROTO_HTTP | CURLPROTO_HTTPS);
#ifdef ZOV_PKG_TEST
    if (!https_only)allowed_protocols |= (long)CURLPROTO_FILE;
    else if (has_file_scheme(url))allowed_protocols |= (long)CURLPROTO_FILE;
#endif
    if (!curl_option(curl, CURLOPT_PROTOCOLS, allowed_protocols, error)
        || !curl_option(curl, CURLOPT_REDIR_PROTOCOLS,
                        redirect_protocol_mask, error))goto done;
#endif
#ifdef ZOV_PKG_TEST
    {
        const char *test_cainfo = getenv("ZOV_PKG_TEST_CAINFO");
        if (test_cainfo && *test_cainfo
            && !curl_string_option(curl, CURLOPT_CAINFO, test_cainfo, error))
            goto done;
    }
#endif
    if (!curl_option(curl, CURLOPT_FOLLOWLOCATION, 1L, error)
        || !curl_option(curl, CURLOPT_MAXREDIRS, 10L, error)
        || !curl_option(curl, CURLOPT_SSL_VERIFYPEER, 1L, error)
        || !curl_option(curl, CURLOPT_SSL_VERIFYHOST, 2L, error)
        || !curl_option(curl, CURLOPT_FAILONERROR, 1L, error)
        || !curl_pointer_option(curl, CURLOPT_WRITEDATA, &sink, error)
        || !curl_size_option(curl, CURLOPT_MAXFILESIZE_LARGE,
                             PKG_DOWNLOAD_MAX_BYTES, error)
        || !curl_string_option(curl, CURLOPT_USERAGENT,
                               "zov-package-fetch/1", error))goto done;
    cc = curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, receive_data);
    if (cc != CURLE_OK) {
        download_error(error, PKG_ERROR_IO, "cannot configure download data handler");
        goto done;
    }
    cc = curl_easy_perform(curl);
    if (cc != CURLE_OK || sink.failed) {
        char msg[256];
        snprintf(msg, sizeof(msg), "download failed: %s", sink.failed ? "size limit or write error" : curl_easy_strerror(cc));
        download_error(error, PKG_ERROR_IO, msg);
        goto done;
    }
    pkg_sha256_final(&sink.hash, bytes);
    pkg_sha256_hex(bytes, actual);
    if (strcmp(actual, digest) != 0) {
        download_error(error, PKG_ERROR_VALUE, "download SHA-256 does not match");
        goto done;
    }
    if (fflush(file) != 0) {
        download_error(error, PKG_ERROR_IO, "cannot flush download temporary file");
        goto done;
    }
#ifndef _WIN32
    if (fsync(fileno(file)) != 0) {
        download_error(error, PKG_ERROR_IO, "cannot sync download temporary file");
        goto done;
    }
#endif
    if (fclose(file) != 0) {
        file = NULL;
        download_error(error, PKG_ERROR_IO, "cannot close download temporary file");
        goto done;
    }
    file = NULL;
    if (!pkg_sha256_file(temp_path, actual) || strcmp(actual, digest) != 0) {
        download_error(error, PKG_ERROR_IO,
                       "download temporary file failed SHA-256 verification");
        goto done;
    }
    if (!publish_verified_file(temp_path, final_path)) {
        download_error(error, PKG_ERROR_IO, "cannot publish verified download");
        goto done;
    }
    strcpy(cached_path, final_path);
    result = 0;
done:
    if (curl)curl_easy_cleanup(curl);
    if (file)fclose(file);
    if (fd >= 0)close(fd);
    if (result != 0)zov_unlink(temp_path);
    return result;
}

int pkg_download_verified(const char *url, const char *expected_sha256,
                          const char *cache_dir, char *cached_path,
                          size_t cached_path_cap, PkgError *error)
{
    return download_verified(url, expected_sha256, cache_dir, cached_path,
                             cached_path_cap, 0, error);
}

int pkg_download_verified_https(const char *url,
                                const char *expected_sha256,
                                const char *cache_dir, char *cached_path,
                                size_t cached_path_cap, PkgError *error)
{
    return download_verified(url, expected_sha256, cache_dir, cached_path,
                             cached_path_cap, 1, error);
}
