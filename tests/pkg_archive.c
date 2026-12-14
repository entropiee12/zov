/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 entropiee and contributors
 */

#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "archive.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef _WIN32
#include <direct.h>
#include <io.h>
#include <windows.h>
#define make_dir(path, mode) _mkdir(path)
#define file_exists(path) (_access(path, 0) == 0)
#else
#include <dirent.h>
#include <unistd.h>
#define make_dir(path, mode) mkdir(path, mode)
#define file_exists(path) (access(path, F_OK) == 0)
#endif

typedef struct Buffer {
    unsigned char *data;
    size_t length;
    size_t capacity;
} Buffer;

static void fail(const char *message)
{
    fprintf(stderr, "pkg archive test: %s\n", message);
    exit(1);
}

static void require(int condition, const char *message)
{
    if (!condition)fail(message);
}

static void reserve(Buffer *buffer, size_t extra)
{
    if (extra > (size_t)-1 - buffer->length)fail("fixture size overflow");
    size_t needed = buffer->length + extra;
    if (needed <= buffer->capacity)return;
    size_t capacity = buffer->capacity ? buffer->capacity : 1024;
    while (capacity < needed) {
        if (capacity > (size_t)-1 / 2)fail("fixture too large");
        capacity *= 2;
    }
    unsigned char *next = realloc(buffer->data, capacity);
    if (!next)fail("out of memory building fixture");
    buffer->data = next;
    buffer->capacity = capacity;
}

static void append(Buffer *buffer, const void *data, size_t length)
{
    reserve(buffer, length);
    memcpy(buffer->data + buffer->length, data, length);
    buffer->length += length;
}

static void append_zeroes(Buffer *buffer, size_t length)
{
    reserve(buffer, length);
    memset(buffer->data + buffer->length, 0, length);
    buffer->length += length;
}

static void put_field(unsigned char *header, size_t offset, size_t width,
                      const char *value)
{
    size_t length = strlen(value);
    require(length < width, "tar fixture field is too long");
    memcpy(header + offset, value, length);
}

static void put_octal(unsigned char *header, size_t offset, size_t width,
                      unsigned long long value)
{
    char field[32];
    require(width <= sizeof(field), "tar fixture octal field too wide");
    int length = snprintf(field, sizeof(field), "%0*llo", (int)width - 1,
                          value);
    require(length == (int)width - 1, "tar fixture octal overflow");
    memcpy(header + offset, field, (size_t)length);
    header[offset + width - 1] = '\0';
}

static void tar_entry(Buffer *tar, const char *path, const void *contents,
                      size_t size, unsigned mode, char type,
                      const char *link_target)
{
    unsigned char header[512];
    memset(header, 0, sizeof(header));
    put_field(header, 0, 100, path);
    put_octal(header, 100, 8, mode);
    put_octal(header, 108, 8, 0);
    put_octal(header, 116, 8, 0);
    put_octal(header, 124, 12, size);
    put_octal(header, 136, 12, 0);
    memset(header + 148, ' ', 8);
    header[156] = (unsigned char)type;
    if (link_target)put_field(header, 157, 100, link_target);
    memcpy(header + 257, "ustar", 5);
    header[262] = '\0';
    memcpy(header + 263, "00", 2);
    unsigned checksum = 0;
    for (size_t i = 0; i < sizeof(header); ++i)checksum += header[i];
    int written = snprintf((char *)header + 148, 7, "%06o", checksum);
    require(written == 6, "tar fixture checksum overflow");
    header[154] = '\0';
    header[155] = ' ';
    append(tar, header, sizeof(header));
    if (size)append(tar, contents, size);
    size_t padding = (512 - (size % 512)) % 512;
    append_zeroes(tar, padding);
}

static void tar_end(Buffer *tar)
{
    append_zeroes(tar, 1024);
}

static uint32_t crc32_bytes(const unsigned char *data, size_t length)
{
    uint32_t crc = 0xffffffffu;
    for (size_t i = 0; i < length; ++i) {
        crc ^= data[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xedb88320u
                                & (uint32_t)-(int32_t)(crc & 1u));
    }
    return crc ^ 0xffffffffu;
}

static void append_u16le(Buffer *buffer, unsigned value)
{
    unsigned char bytes[2] = {(unsigned char)value,
                              (unsigned char)(value >> 8)};
    append(buffer, bytes, sizeof(bytes));
}

static void append_u32le(Buffer *buffer, uint32_t value)
{
    unsigned char bytes[4] = {(unsigned char)value,
                              (unsigned char)(value >> 8),
                              (unsigned char)(value >> 16),
                              (unsigned char)(value >> 24)};
    append(buffer, bytes, sizeof(bytes));
}

static Buffer gzip_stored(const Buffer *plain)
{
    Buffer gzip = {0};
    static const unsigned char header[10] = {
        0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 0, 255
    };
    append(&gzip, header, sizeof(header));
    size_t offset = 0;
    do {
        size_t block = plain->length - offset;
        if (block > 65535)block = 65535;
        unsigned char final = offset + block == plain->length ? 1 : 0;
        append(&gzip, &final, 1);
        append_u16le(&gzip, (unsigned)block);
        append_u16le(&gzip, (unsigned)(block ^ 0xffffu));
        if (block)append(&gzip, plain->data + offset, block);
        offset += block;
    } while (offset < plain->length);
    append_u32le(&gzip, crc32_bytes(plain->data, plain->length));
    append_u32le(&gzip, (uint32_t)plain->length);
    return gzip;
}

static void path_join(char *out, size_t capacity, const char *a,
                      const char *b)
{
    int n = snprintf(out, capacity, "%s/%s", a, b);
    require(n >= 0 && (size_t)n < capacity, "test path too long");
}

static void write_gzip(const char *path, const Buffer *plain)
{
    Buffer gzip = gzip_stored(plain);
    FILE *file = fopen(path, "wb");
    require(file != NULL, "cannot create gzip fixture");
    require(fwrite(gzip.data, 1, gzip.length, file) == gzip.length,
            "cannot write gzip fixture");
    require(fclose(file) == 0, "cannot close gzip fixture");
    free(gzip.data);
}

static void write_bytes(const char *path, const unsigned char *data,
                        size_t length)
{
    FILE *file = fopen(path, "wb");
    require(file != NULL, "cannot create archive fixture");
    require(fwrite(data, 1, length, file) == length,
            "cannot write archive fixture");
    require(fclose(file) == 0, "cannot close archive fixture");
}

static void corrupt_gzip_trailer(const char *archive_path, size_t offset)
{
    FILE *file = fopen(archive_path, "r+b");
    require(file != NULL, "cannot open gzip fixture for corruption");
    require(fseek(file, 0, SEEK_END) == 0, "cannot seek gzip fixture");
    long length = ftell(file);
    require(length >= 8, "gzip fixture is too short");
    require(fseek(file, length - 8 + (long)offset, SEEK_SET) == 0,
            "cannot seek gzip trailer");
    int byte = fgetc(file);
    require(byte != EOF, "cannot read gzip trailer");
    require(fseek(file, -1, SEEK_CUR) == 0, "cannot rewind gzip trailer");
    require(fputc(byte ^ 1, file) != EOF, "cannot corrupt gzip trailer");
    require(fclose(file) == 0, "cannot close corrupted gzip fixture");
}

static void make_destination(const char *path)
{
    require(make_dir(path, 0700) == 0, "cannot create extraction destination");
}

static int directory_is_empty(const char *path)
{
#ifdef _WIN32
    char pattern[8192];
    int n = snprintf(pattern, sizeof(pattern), "%s\\*", path);
    require(n >= 0 && (size_t)n < sizeof(pattern), "directory pattern too long");
    WIN32_FIND_DATAA data;
    HANDLE search = FindFirstFileA(pattern, &data);
    if (search == INVALID_HANDLE_VALUE)return 0;
    int empty = 1;
    do {
        if (strcmp(data.cFileName, ".") != 0
            && strcmp(data.cFileName, "..") != 0) {
            empty = 0;
            break;
        }
    } while (FindNextFileA(search, &data));
    FindClose(search);
    return empty;
#else
    DIR *directory = opendir(path);
    if (!directory)return 0;
    int empty = 1;
    struct dirent *entry;
    while ((entry = readdir(directory)) != NULL) {
        if (strcmp(entry->d_name, ".") != 0
            && strcmp(entry->d_name, "..") != 0) {
            empty = 0;
            break;
        }
    }
    closedir(directory);
    return empty;
#endif
}

static void extract_ok(const char *root, const char *name, const Buffer *tar,
                       char *destination, size_t destination_capacity,
                       const char *expected_root_relative)
{
    char archive_path[8192], package_root[8192], expected_root[8192];
    path_join(archive_path, sizeof(archive_path), root, name);
    size_t n = strlen(archive_path);
    require(n + sizeof(".tar.gz") < sizeof(archive_path), "archive path too long");
    memcpy(archive_path + n, ".tar.gz", sizeof(".tar.gz"));
    path_join(destination, destination_capacity, root, name);
    make_destination(destination);
    write_gzip(archive_path, tar);
    PkgError error;
    if (pkg_archive_extract_tar_gz(archive_path, destination, package_root,
                                   sizeof(package_root), &error) != 0) {
        fprintf(stderr, "pkg archive test: %s: %s\n", name, error.message);
        exit(1);
    }
    if (expected_root_relative[0])
        path_join(expected_root, sizeof(expected_root), destination,
                  expected_root_relative);
    else
        snprintf(expected_root, sizeof(expected_root), "%s", destination);
    require(strcmp(package_root, expected_root) == 0,
            "reported package root differs from expected layout");
}

static void extract_bad(const char *root, const char *name,
                        const unsigned char *gzip, size_t gzip_length)
{
    char archive_path[8192], destination[8192];
    path_join(archive_path, sizeof(archive_path), root, name);
    size_t n = strlen(archive_path);
    require(n + sizeof(".tar.gz") < sizeof(archive_path), "archive path too long");
    memcpy(archive_path + n, ".tar.gz", sizeof(".tar.gz"));
    path_join(destination, sizeof(destination), root, name);
    make_destination(destination);
    write_bytes(archive_path, gzip, gzip_length);
    char package_root[8192];
    PkgError error;
    if (pkg_archive_extract_tar_gz(archive_path, destination, package_root,
                                   sizeof(package_root), &error) == 0) {
        fprintf(stderr, "pkg archive test: invalid fixture unexpectedly extracted: %s\n",
                name);
        exit(1);
    }
    require(error.message[0] != '\0', "archive failure has no diagnostic");
}

static void verify_file(const char *path, const char *expected)
{
    char contents[512];
    FILE *file = fopen(path, "rb");
    require(file != NULL, "expected extracted file is missing");
    size_t length = fread(contents, 1, sizeof(contents) - 1, file);
    require(!ferror(file), "cannot read extracted file");
    contents[length] = '\0';
    require(fclose(file) == 0, "cannot close extracted file");
    require(strcmp(contents, expected) == 0, "extracted file contents differ");
}

static void write_file(const char *path, const void *contents, size_t length)
{
    FILE *file = fopen(path, "wb");
    require(file != NULL, "cannot create host-tar fixture file");
    require(fwrite(contents, 1, length, file) == length,
            "cannot write host-tar fixture file");
    require(fclose(file) == 0, "cannot close host-tar fixture file");
}

static void make_pax_path(Buffer *tar, const char *path, const char *contents)
{
    char record[1024];
    size_t path_length = strlen(path);
    size_t length = path_length + 7;
    for (;;) {
        size_t digits = 1;
        for (size_t n = length; n >= 10; n /= 10)digits++;
        size_t next = digits + path_length + 7;
        if (next == length)break;
        length = next;
    }
    int n = snprintf(record, sizeof(record), "%zu path=%s\n", length, path);
    require(n >= 0 && (size_t)n == length, "cannot build PAX path record");
    tar_entry(tar, "PaxHeader/local", record, length, 0644, 'x', NULL);
    tar_entry(tar, "placeholder", contents, strlen(contents), 0644, '0', NULL);
}

static void test_root_layouts(const char *root)
{
    Buffer tar = {0};
    char destination[8192], path[8192];
    static const char manifest[] = "[package]\nname = \"root\"\n";
    static const char source[] = "fn main() void = {};\n";
    tar_entry(&tar, "zov.toml", manifest, sizeof(manifest) - 1, 0644, '0', NULL);
    tar_entry(&tar, "src/", NULL, 0, 0750, '5', NULL);
    tar_entry(&tar, "src/main.zov", source, sizeof(source) - 1, 0750, '0', NULL);
    tar_end(&tar);
    extract_ok(root, "root-layout", &tar, destination, sizeof(destination), "");
    path_join(path, sizeof(path), destination, "zov.toml");
    verify_file(path, manifest);
    path_join(path, sizeof(path), destination, "src/main.zov");
    verify_file(path, source);
#ifndef _WIN32
    struct stat st;
    require(stat(path, &st) == 0 && (st.st_mode & 0777) == 0750,
            "regular file mode was not preserved");
    path_join(path, sizeof(path), destination, "src");
    require(stat(path, &st) == 0 && (st.st_mode & 0777) == 0750,
            "directory mode was not preserved");
#endif
    free(tar.data);

    memset(&tar, 0, sizeof(tar));
    tar_entry(&tar, "demo/", NULL, 0, 0755, '5', NULL);
    tar_entry(&tar, "demo/zov.toml", manifest, sizeof(manifest) - 1,
              0644, '0', NULL);
    tar_entry(&tar, "demo/src/", NULL, 0, 0755, '5', NULL);
    tar_entry(&tar, "demo/src/main.zov", source, sizeof(source) - 1,
              0644, '0', NULL);
    tar_end(&tar);
    extract_ok(root, "one-child-layout", &tar, destination, sizeof(destination),
               "demo");
    path_join(path, sizeof(path), destination, "demo/zov.toml");
    verify_file(path, manifest);
    path_join(path, sizeof(path), destination, "demo/src/main.zov");
    verify_file(path, source);
    free(tar.data);
}

#ifdef _WIN32
static size_t windows_long_path_length(const char *root,
                                      const char *destination_name,
                                      size_t preferred)
{
    const size_t path_limit = 240;
    size_t root_length = strlen(root);
    size_t name_length = strlen(destination_name);
    require(root_length <= (size_t)-1 - name_length - 2,
            "Windows long-path fixture base is too large");
    size_t base_length = root_length + name_length + 2;
    require(base_length < path_limit && path_limit - base_length - 1 > 105,
            "TMPDIR is too long for Windows long-name fixtures under 240 characters");
    size_t available = path_limit - base_length - 1;
    return preferred < available ? preferred : available;
}
#endif

static void test_long_names(const char *root)
{
    Buffer tar = {0};
    char path[8192], destination[8192];
    const char *content = "long path contents";
    char pax_path[8192];
    size_t pax_path_length = 220;
#ifdef _WIN32
    pax_path_length = windows_long_path_length(root, "pax-long-path",
                                               pax_path_length);
#endif
    require(pax_path_length > 100 && pax_path_length < sizeof(pax_path),
            "PAX long-path fixture length is invalid");
    memset(pax_path, 'p', pax_path_length);
    pax_path[pax_path_length] = '\0';
    memcpy(pax_path, "long/", 5);
    tar_entry(&tar, "long/", NULL, 0, 0755, '5', NULL);
    make_pax_path(&tar, pax_path, content);
    tar_end(&tar);
    extract_ok(root, "pax-long-path", &tar, destination, sizeof(destination),
               "long");
    path_join(path, sizeof(path), destination, pax_path);
    verify_file(path, content);
    free(tar.data);

    memset(&tar, 0, sizeof(tar));
    char gnu_path[8192];
    size_t gnu_path_length = 140;
#ifdef _WIN32
    gnu_path_length = windows_long_path_length(root, "gnu-long-path",
                                               gnu_path_length);
#endif
    require(gnu_path_length > 100 && gnu_path_length < sizeof(gnu_path),
            "GNU long-path fixture length is invalid");
    memset(gnu_path, 'g', gnu_path_length);
    gnu_path[gnu_path_length] = '\0';
    memcpy(gnu_path, "gnu/", 4);
    tar_entry(&tar, "gnu/", NULL, 0, 0755, '5', NULL);
    Buffer long_name = {0};
    append(&long_name, gnu_path, strlen(gnu_path) + 1);
    tar_entry(&tar, "././@LongLink", long_name.data, long_name.length,
              0644, 'L', NULL);
    tar_entry(&tar, "placeholder", content, strlen(content), 0644, '0', NULL);
    tar_end(&tar);
    extract_ok(root, "gnu-long-path", &tar, destination, sizeof(destination),
               "gnu");
    path_join(path, sizeof(path), destination, gnu_path);
    verify_file(path, content);
    free(long_name.data);
    free(tar.data);
}

static void test_links(const char *root)
{
    Buffer tar = {0};
    char destination[8192], path[8192], target[8192];
    static const char data[] = "linked payload";
    tar_entry(&tar, "target.txt", data, sizeof(data) - 1, 0644, '0', NULL);
    tar_entry(&tar, "hard.txt", NULL, 0, 0644, '1', "target.txt");
    tar_end(&tar);
    extract_ok(root, "valid-hardlink", &tar, destination, sizeof(destination), "");
    path_join(path, sizeof(path), destination, "hard.txt");
    verify_file(path, data);
#ifndef _WIN32
    struct stat original_stat, hardlink_stat;
    path_join(target, sizeof(target), destination, "target.txt");
    require(stat(path, &hardlink_stat) == 0
            && stat(target, &original_stat) == 0
            && hardlink_stat.st_ino == original_stat.st_ino,
            "hardlink did not retain the target inode");
#endif
    free(tar.data);

#ifndef _WIN32
    memset(&tar, 0, sizeof(tar));
    tar_entry(&tar, "target.txt", data, sizeof(data) - 1, 0644, '0', NULL);
    tar_entry(&tar, "soft.txt", NULL, 0, 0777, '2', "target.txt");
    tar_end(&tar);
    extract_ok(root, "valid-symlink", &tar, destination, sizeof(destination), "");
    path_join(path, sizeof(path), destination, "soft.txt");
    path_join(target, sizeof(target), destination, "target.txt");
    verify_file(path, data);
    struct stat link_stat;
    char link_text[128];
    ssize_t link_length = readlink(path, link_text, sizeof(link_text) - 1);
    require(lstat(path, &link_stat) == 0 && S_ISLNK(link_stat.st_mode)
            && link_length == (ssize_t)strlen("target.txt"),
            "safe symlink was not created");
    link_text[link_length] = '\0';
    require(strcmp(link_text, "target.txt") == 0,
            "safe symlink target changed");
    require(file_exists(target), "symlink target is missing");
    free(tar.data);

    /* Released Unix toolchains contain bin/zovc -> zov.  The link's parent
     * directory must resolve to bin/zov without reading past that prefix. */
    memset(&tar, 0, sizeof(tar));
    tar_entry(&tar, "bin", NULL, 0, 0755, '5', NULL);
    tar_entry(&tar, "bin/zov", data, sizeof(data) - 1, 0755, '0', NULL);
    tar_entry(&tar, "bin/zovc", NULL, 0, 0777, '2', "zov");
    tar_end(&tar);
    extract_ok(root, "valid-nested-symlink", &tar, destination,
               sizeof(destination), "bin");
    path_join(path, sizeof(path), destination, "bin/zovc");
    path_join(target, sizeof(target), destination, "bin/zov");
    link_length = readlink(path, link_text, sizeof(link_text) - 1);
    require(lstat(path, &link_stat) == 0 && S_ISLNK(link_stat.st_mode)
            && link_length == (ssize_t)strlen("zov"),
            "nested toolchain symlink was not created");
    link_text[link_length] = '\0';
    require(strcmp(link_text, "zov") == 0 && file_exists(target),
            "nested toolchain symlink target changed");
    free(tar.data);
#endif

    /* The file is materialized before the symlink is created. On Windows the
     * platform may reject symlink creation; any such failure must roll back
     * the already written file and leave staging empty. */
    memset(&tar, 0, sizeof(tar));
    tar_entry(&tar, "payload.txt", data, sizeof(data) - 1, 0444, '0', NULL);
    tar_entry(&tar, "soft.txt", NULL, 0, 0777, '2', "payload.txt");
    tar_end(&tar);
    char archive_path[8192];
    path_join(archive_path, sizeof(archive_path), root,
              "rollback-link.tar.gz");
    path_join(destination, sizeof(destination), root, "rollback-link");
    make_destination(destination);
    write_gzip(archive_path, &tar);
    PkgError error;
    int result = pkg_archive_extract_tar_gz(archive_path, destination,
                                            target, sizeof(target), &error);
    if (result == 0) {
        path_join(path, sizeof(path), destination, "soft.txt");
        verify_file(path, data);
    } else {
        require(directory_is_empty(destination),
                "failed link extraction left partial files");
#ifdef _WIN32
        require(strstr(error.message, "symbolic link") != NULL,
                "Windows link failure diagnostic is unclear");
#else
        fprintf(stderr, "pkg archive test: unexpected link failure: %s\n",
                error.message);
        exit(1);
#endif
    }
    free(tar.data);

    memset(&tar, 0, sizeof(tar));
    tar_entry(&tar, "link-out", NULL, 0, 0777, '2', "../outside");
    tar_end(&tar);
    Buffer gzip = gzip_stored(&tar);
    extract_bad(root, "escaping-symlink", gzip.data, gzip.length);
    free(gzip.data);
    free(tar.data);

#ifdef _WIN32
    memset(&tar, 0, sizeof(tar));
    tar_entry(&tar, "link-out", NULL, 0, 0777, '2', ".. /outside");
    tar_end(&tar);
    gzip = gzip_stored(&tar);
    extract_bad(root, "escaping-win32-symlink", gzip.data, gzip.length);
    free(gzip.data);
    free(tar.data);
#endif

    memset(&tar, 0, sizeof(tar));
    tar_entry(&tar, "link-out", NULL, 0, 0777, '2', "/tmp/zov-archive-unsafe-target");
    tar_end(&tar);
    gzip = gzip_stored(&tar);
    extract_bad(root, "absolute-symlink", gzip.data, gzip.length);
    free(gzip.data);
    free(tar.data);

    memset(&tar, 0, sizeof(tar));
    tar_entry(&tar, "hard-out", NULL, 0, 0644, '1', "../outside");
    tar_end(&tar);
    gzip = gzip_stored(&tar);
    extract_bad(root, "escaping-hardlink", gzip.data, gzip.length);
    free(gzip.data);
    free(tar.data);

    memset(&tar, 0, sizeof(tar));
    tar_entry(&tar, "real/", NULL, 0, 0755, '5', NULL);
    tar_entry(&tar, "link-dir", NULL, 0, 0777, '2', "real");
    tar_entry(&tar, "link-dir/child.txt", data, sizeof(data) - 1,
              0644, '0', NULL);
    tar_end(&tar);
    gzip = gzip_stored(&tar);
    extract_bad(root, "link-as-parent", gzip.data, gzip.length);
    free(gzip.data);
    free(tar.data);
}

static void test_rejections(const char *root)
{
    static const char payload[] = "x";
    const char *bad_paths[] = {
        "../escape.txt", "C:/drive.txt",
#ifdef _WIN32
        ".. /escape.txt", ". /escape.txt", "safe./escape.txt",
#endif
    };
    char escaped_path[8192];
    path_join(escaped_path, sizeof(escaped_path), root, "escape.txt");
    require(!file_exists(escaped_path), "traversal sentinel already exists");
    for (size_t i = 0; i < sizeof(bad_paths) / sizeof(bad_paths[0]); ++i) {
        Buffer tar = {0};
        tar_entry(&tar, bad_paths[i], payload, sizeof(payload) - 1,
                  0644, '0', NULL);
        tar_end(&tar);
        Buffer gzip = gzip_stored(&tar);
        char name[64];
        snprintf(name, sizeof(name), "bad-path-%zu", i);
        extract_bad(root, name, gzip.data, gzip.length);
        free(gzip.data);
        free(tar.data);
    }
    require(!file_exists(escaped_path), "traversal wrote outside destination");

    char absolute_path[8192];
    path_join(absolute_path, sizeof(absolute_path), root, "absolute-escape.txt");
    require(!file_exists(absolute_path), "absolute-path sentinel already exists");
    Buffer absolute_tar = {0};
    make_pax_path(&absolute_tar, absolute_path, payload);
    tar_end(&absolute_tar);
    Buffer absolute_gzip = gzip_stored(&absolute_tar);
    extract_bad(root, "absolute-path", absolute_gzip.data, absolute_gzip.length);
    require(!file_exists(absolute_path), "absolute path wrote outside destination");
    free(absolute_gzip.data);
    free(absolute_tar.data);

    const char types[] = {'3', '4', '6', 'S'};
    for (size_t i = 0; i < sizeof(types); ++i) {
        Buffer tar = {0};
        tar_entry(&tar, "special", NULL, 0, 0600, types[i], NULL);
        tar_end(&tar);
        Buffer gzip = gzip_stored(&tar);
        char name[64];
        snprintf(name, sizeof(name), "special-%c", types[i]);
        extract_bad(root, name, gzip.data, gzip.length);
        free(gzip.data);
        free(tar.data);
    }

    Buffer tar = {0};
    tar_entry(&tar, "bad-checksum", payload, sizeof(payload) - 1,
              0644, '0', NULL);
    tar_end(&tar);
    tar.data[0] ^= 1;
    Buffer gzip = gzip_stored(&tar);
    extract_bad(root, "bad-tar-checksum", gzip.data, gzip.length);
    free(gzip.data);
    free(tar.data);
}

static void test_gzip_trailer(const char *root)
{
    Buffer tar = {0};
    static const char payload[] = "gzip trailer";
    tar_entry(&tar, "file", payload, sizeof(payload) - 1, 0644, '0', NULL);
    tar_end(&tar);
    Buffer gzip = gzip_stored(&tar);
    char path[8192], destination[8192];
    path_join(path, sizeof(path), root, "bad-crc.tar.gz");
    path_join(destination, sizeof(destination), root, "bad-crc");
    make_destination(destination);
    write_bytes(path, gzip.data, gzip.length);
    corrupt_gzip_trailer(path, 0);
    char package_root[8192];
    PkgError error;
    require(pkg_archive_extract_tar_gz(path, destination, package_root,
                                       sizeof(package_root), &error) != 0,
            "bad gzip CRC was accepted");

    path_join(path, sizeof(path), root, "bad-isize.tar.gz");
    path_join(destination, sizeof(destination), root, "bad-isize");
    make_destination(destination);
    write_bytes(path, gzip.data, gzip.length);
    corrupt_gzip_trailer(path, 7);
    require(pkg_archive_extract_tar_gz(path, destination, package_root,
                                       sizeof(package_root), &error) != 0,
            "bad gzip ISIZE was accepted");
    free(gzip.data);
    free(tar.data);
}

static void prepare_host_gzip_fixture(const char *root)
{
    char source_root[8192], source_dir[8192], path[8192];
    path_join(source_root, sizeof(source_root), root, "host-source");
    make_destination(source_root);
    path_join(source_dir, sizeof(source_dir), source_root, "src");
    make_destination(source_dir);
    path_join(path, sizeof(path), source_root, "zov.toml");
    static const char manifest[] = "[package]\nname = \"host-tar\"\nversion = \"1.0.0\"\n";
    write_file(path, manifest, sizeof(manifest) - 1);

    path_join(path, sizeof(path), source_dir, "large.txt");
    unsigned char large[32768];
    for (size_t i = 0; i < sizeof(large); ++i)
        large[i] = (unsigned char)('a' + (i % 7));
    write_file(path, large, sizeof(large));
}

static void test_host_gzip(const char *root, const char *archive_path)
{
    char destination[8192], package_root[8192], path[8192];
    path_join(destination, sizeof(destination), root, "host-gzip-output");
    make_destination(destination);
    PkgError error;
    if (pkg_archive_extract_tar_gz(archive_path, destination, package_root,
                                   sizeof(package_root), &error) != 0) {
        fprintf(stderr, "pkg archive test: host gzip fixture: %s\n",
                error.message);
        exit(1);
    }
    require(strcmp(package_root, destination) == 0,
            "host gzip package root is incorrect");
    path_join(path, sizeof(path), destination, "zov.toml");
    verify_file(path, "[package]\nname = \"host-tar\"\nversion = \"1.0.0\"\n");
    path_join(path, sizeof(path), destination, "src/large.txt");
    FILE *file = fopen(path, "rb");
    require(file != NULL, "host gzip file was not extracted");
    unsigned char actual[32768];
    require(fread(actual, 1, sizeof(actual), file) == sizeof(actual),
            "host gzip file length differs");
    require(fclose(file) == 0, "cannot close host gzip output");
    for (size_t i = 0; i < sizeof(actual); ++i)
        require(actual[i] == (unsigned char)('a' + (i % 7)),
                "host gzip file contents differ");
}

int main(int argc, char **argv)
{
    if (argc == 4 && strcmp(argv[1], "--verify-host-gzip") == 0) {
        test_host_gzip(argv[2], argv[3]);
        puts("pkg archive host gzip test passed");
        return 0;
    }
    require(argc == 2, "usage: pkg_archive <temporary-root>");
    require(file_exists(argv[1]), "temporary root does not exist");
    test_root_layouts(argv[1]);
    test_long_names(argv[1]);
    test_links(argv[1]);
    test_rejections(argv[1]);
    test_gzip_trailer(argv[1]);
    prepare_host_gzip_fixture(argv[1]);
    puts("pkg archive extraction tests passed");
    return 0;
}
