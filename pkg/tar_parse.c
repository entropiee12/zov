/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "tar_internal.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ARCHIVE_PATH_CAP 4096
#define ARCHIVE_ENTRY_CAP 100000
#define ARCHIVE_META_CAP (1024u * 1024u)
#define ARCHIVE_EXPANDED_CAP ((uint64_t)1073741824)

static int path_component_is_safe(const char *component, size_t length)
{
#ifdef _WIN32
    /* Win32 ignores trailing dots and spaces. Preserve literal dot segments,
       which the callers handle explicitly, but reject their aliases. */
    if (!((length == 1 && component[0] == '.')
          || (length == 2 && component[0] == '.' && component[1] == '.'))
        && length && (component[length - 1] == '.'
                      || component[length - 1] == ' '))return 0;
#else
    (void)component;
    (void)length;
#endif
    return 1;
}

typedef struct PaxOverrides {
    char path[ARCHIVE_PATH_CAP];
    char linkpath[ARCHIVE_PATH_CAP];
    uint64_t size;
    int has_path;
    int has_linkpath;
    int has_size;
} PaxOverrides;

static void archive_error(PkgError *error, PkgErrorCode code,
                          const char *message)
{
    if (!error)return;
    memset(error, 0, sizeof(*error));
    error->code = code;
    snprintf(error->message, sizeof(error->message), "%s", message);
}

static void archive_errorf(PkgError *error, PkgErrorCode code,
                           const char *format, const char *value)
{
    if (!error)return;
    memset(error, 0, sizeof(*error));
    error->code = code;
    snprintf(error->message, sizeof(error->message), format, value);
}

static int parse_octal(const unsigned char *text, size_t length,
                       uint64_t *value)
{
    uint64_t result = 0;
    size_t i = 0;
    int saw_digit = 0;
    while (i < length && (text[i] == ' ' || text[i] == '\0'))i++;
    for (; i < length && text[i] >= '0' && text[i] <= '7'; ++i) {
        if (result > (UINT64_MAX >> 3))return 0;
        result = (result << 3) | (uint64_t)(text[i] - '0');
        saw_digit = 1;
    }
    for (; i < length; ++i)
        if (text[i] != ' ' && text[i] != '\0')return 0;
    *value = saw_digit ? result : 0;
    return 1;
}

static int parse_decimal(const char *text, size_t length, uint64_t *value)
{
    uint64_t result = 0;
    if (!length)return 0;
    for (size_t i = 0; i < length; ++i) {
        if (text[i] < '0' || text[i] > '9'
            || result > (UINT64_MAX - 9u) / 10u)return 0;
        result = result * 10u + (uint64_t)(text[i] - '0');
    }
    *value = result;
    return 1;
}

static int field_string(const unsigned char *field, size_t field_len,
                        char *out, size_t out_cap)
{
    size_t length = 0;
    while (length < field_len && field[length])length++;
    if (length >= out_cap)return 0;
    memcpy(out, field, length);
    out[length] = '\0';
    return 1;
}

static int normalize_member_path(const char *input, char *out, size_t out_cap,
                                 int allow_root)
{
    char copy[ARCHIVE_PATH_CAP];
    size_t length = strlen(input), used = 0;
    if (!length || length >= sizeof(copy))return 0;
    memcpy(copy, input, length + 1);
    for (size_t i = 0; i < length; ++i)
        if (copy[i] == '\\')copy[i] = '/';
    if (copy[0] == '/' || copy[0] == '\0'
        || (length >= 2 && copy[1] == ':'))return 0;
    size_t pos = 0;
    while (pos < length) {
        while (pos < length && copy[pos] == '/')pos++;
        size_t start = pos;
        while (pos < length && copy[pos] != '/')pos++;
        size_t part = pos - start;
        if (!part)continue;
        if (!path_component_is_safe(copy + start, part))return 0;
        if (part == 1 && copy[start] == '.')continue;
        if ((part == 2 && copy[start] == '.' && copy[start + 1] == '.')
            || memchr(copy + start, ':', part))return 0;
        if (used && used + 1 >= out_cap)return 0;
        if (used)out[used++] = '/';
        if (part >= out_cap - used)return 0;
        memcpy(out + used, copy + start, part);
        used += part;
    }
    if (!used && !allow_root)return 0;
    if (used >= out_cap)return 0;
    out[used] = '\0';
    return 1;
}

static int normalize_symlink_target(const char *link_path, const char *target,
                                    char *normalized, size_t normalized_cap,
                                    char *resolved, size_t resolved_cap)
{
    char path_copy[ARCHIVE_PATH_CAP], target_copy[ARCHIVE_PATH_CAP];
    char result[ARCHIVE_PATH_CAP];
    size_t target_len = strlen(target), result_len = 0;
    if (!target_len || target_len >= sizeof(target_copy))return 0;
    memcpy(target_copy, target, target_len + 1);
    for (size_t i = 0; i < target_len; ++i)
        if (target_copy[i] == '\\')target_copy[i] = '/';
    if (target_copy[0] == '/' || (target_len >= 2 && target_copy[1] == ':'))
        return 0;
    if (strlen(link_path) >= sizeof(path_copy))return 0;
    strcpy(path_copy, link_path);
    char *last = strrchr(path_copy, '/');
    if (last)*last = '\0';
    else path_copy[0] = '\0';
    for (size_t i = 0; path_copy[i];) {
        if (result_len && result_len + 1 >= sizeof(result))return 0;
        if (result_len)result[result_len++] = '/';
        size_t start = i;
        while (path_copy[i] && path_copy[i] != '/')i++;
        size_t part = i - start;
        if (part >= sizeof(result) - result_len)return 0;
        memcpy(result + result_len, path_copy + start, part);
        result_len += part;
        if (path_copy[i] == '/')i++;
    }
    if (result_len)result[result_len] = '\0';
    size_t pos = 0;
    while (pos < target_len) {
        while (pos < target_len && target_copy[pos] == '/')pos++;
        size_t start = pos;
        while (pos < target_len && target_copy[pos] != '/')pos++;
        size_t part = pos - start;
        if (!part || (part == 1 && target_copy[start] == '.'))continue;
        if (!path_component_is_safe(target_copy + start, part))return 0;
        if (memchr(target_copy + start, ':', part))return 0;
        if (part == 2 && target_copy[start] == '.'
            && target_copy[start + 1] == '.') {
            if (!result_len)return 0;
            while (result_len && result[result_len - 1] != '/')result_len--;
            if (result_len)result_len--;
        } else {
            if (result_len && result_len + 1 >= sizeof(result))return 0;
            if (result_len)result[result_len++] = '/';
            if (part >= sizeof(result) - result_len)return 0;
            memcpy(result + result_len, target_copy + start, part);
            result_len += part;
        }
    }
    if (result_len >= resolved_cap || target_len >= normalized_cap)return 0;
    result[result_len] = '\0';
    memcpy(resolved, result, result_len + 1);
    /* The original relative spelling is retained for the filesystem link. */
    memcpy(normalized, target_copy, target_len + 1);
    return 1;
}

static char *copy_string(const char *text)
{
    size_t length = strlen(text) + 1;
    char *copy = malloc(length);
    if (copy)memcpy(copy, text, length);
    return copy;
}

static int entries_push(EntryList *list, const ArchiveEntry *entry)
{
    if (list->len >= ARCHIVE_ENTRY_CAP)return 0;
    if (list->len == list->cap) {
        size_t next = list->cap ? list->cap * 2 : 32;
        if (next > ARCHIVE_ENTRY_CAP)next = ARCHIVE_ENTRY_CAP;
        ArchiveEntry *items = realloc(list->items, next * sizeof(*items));
        if (!items)return 0;
        list->items = items;
        list->cap = next;
    }
    list->items[list->len++] = *entry;
    return 1;
}

void pkg_tar_entries_free(EntryList *list)
{
    for (size_t i = 0; i < list->len; ++i) {
        free(list->items[i].path);
        free(list->items[i].link_target);
    }
    free(list->items);
    memset(list, 0, sizeof(*list));
}

static int read_exact(FILE *file, void *buffer, size_t length)
{
    return fread(buffer, 1, length, file) == length;
}

static int skip_bytes(FILE *file, uint64_t length)
{
    unsigned char buffer[8192];
    while (length) {
        size_t count = length > sizeof(buffer) ? sizeof(buffer) : (size_t)length;
        if (!read_exact(file, buffer, count))return 0;
        length -= count;
    }
    return 1;
}

static int tar_header_checksum(const unsigned char header[512])
{
    uint64_t expected, sum = 0;
    if (!parse_octal(header + 148, 8, &expected))return 0;
    for (size_t i = 0; i < 512; ++i)
        sum += i >= 148 && i < 156 ? (unsigned char)' ' : header[i];
    return expected == sum;
}

static int all_zero(const unsigned char *data, size_t length)
{
    for (size_t i = 0; i < length; ++i)
        if (data[i])return 0;
    return 1;
}

static int set_override(char *dest, size_t cap, const char *value, size_t len)
{
    if (len >= cap || memchr(value, '\0', len))return 0;
    memcpy(dest, value, len);
    dest[len] = '\0';
    return 1;
}

static int parse_pax(const unsigned char *data, size_t length,
                     PaxOverrides *overrides, PkgError *error)
{
    size_t pos = 0;
    while (pos < length) {
        size_t digits = pos;
        uint64_t record_len = 0;
        while (pos < length && data[pos] >= '0' && data[pos] <= '9') {
            if (record_len > (UINT64_MAX - 9u) / 10u)goto malformed;
            record_len = record_len * 10u + (uint64_t)(data[pos++] - '0');
        }
        if (pos == digits || pos >= length || data[pos++] != ' '
            || record_len < pos - digits + 2
            || record_len > length - digits)goto malformed;
        size_t end = digits + (size_t)record_len;
        if (data[end - 1] != '\n')goto malformed;
        const unsigned char *equals = memchr(data + pos, '=', end - 1 - pos);
        if (!equals)goto malformed;
        size_t key_len = (size_t)(equals - (data + pos));
        const char *value = (const char *)equals + 1;
        size_t value_len = (size_t)((data + end - 1) - (const unsigned char *)value);
        if (key_len == 4 && !memcmp(data + pos, "path", 4)) {
            if (!set_override(overrides->path, sizeof(overrides->path),
                              value, value_len))goto malformed;
            overrides->has_path = 1;
        } else if (key_len == 8 && !memcmp(data + pos, "linkpath", 8)) {
            if (!set_override(overrides->linkpath,
                              sizeof(overrides->linkpath), value, value_len))
                goto malformed;
            overrides->has_linkpath = 1;
        } else if (key_len == 4 && !memcmp(data + pos, "size", 4)) {
            if (!parse_decimal(value, value_len, &overrides->size))goto malformed;
            overrides->has_size = 1;
        } else if (key_len >= 11
                   && !memcmp(data + pos, "GNU.sparse.", 11)) {
            archive_error(error, PKG_ERROR_VALUE,
                          "sparse tar entries are not supported");
            return 0;
        }
        pos = end;
    }
    return 1;
malformed:
    archive_error(error, PKG_ERROR_VALUE, "malformed PAX archive metadata");
    return 0;
}

static int padded_size(uint64_t size, uint64_t *padded)
{
    uint64_t rem = size & 511u;
    uint64_t extra = rem ? 512u - rem : 0;
    if (size > UINT64_MAX - extra)return 0;
    *padded = size + extra;
    return 1;
}

static int metadata_payload(FILE *file, uint64_t size,
                            unsigned char **payload, size_t *length,
                            PkgError *error)
{
    uint64_t padded;
    if (size > ARCHIVE_META_CAP || !padded_size(size, &padded)) {
        archive_error(error, PKG_ERROR_VALUE,
                      "tar metadata record exceeds the 1 MiB safety limit");
        return 0;
    }
    unsigned char *data = malloc((size_t)size + 1);
    if (!data) {
        archive_error(error, PKG_ERROR_MEMORY,
                      "cannot allocate tar metadata record");
        return 0;
    }
    if (!read_exact(file, data, (size_t)size)
        || !skip_bytes(file, padded - size)) {
        free(data);
        archive_error(error, PKG_ERROR_VALUE,
                      "truncated tar metadata record");
        return 0;
    }
    data[size] = '\0';
    *payload = data;
    *length = (size_t)size;
    return 1;
}

static int tar_name(const unsigned char header[512], char *out, size_t cap)
{
    char name[101], prefix[156];
    if (!field_string(header, 100, name, sizeof(name))
        || !field_string(header + 345, 155, prefix, sizeof(prefix)))return 0;
    if (memcmp(header + 257, "ustar", 5) == 0 && prefix[0]) {
        if (snprintf(out, cap, "%s/%s", prefix, name) >= (int)cap)return 0;
    } else if (snprintf(out, cap, "%s", name) >= (int)cap) {
        return 0;
    }
    return 1;
}

static void reset_local_pax(PaxOverrides *pax)
{
    memset(pax, 0, sizeof(*pax));
}

static int long_name_payload(const unsigned char *data, size_t length,
                             char *out, size_t cap)
{
    size_t used = 0;
    while (used < length && data[used] && data[used] != '\n')used++;
    if (used >= cap)return 0;
    memcpy(out, data, used);
    out[used] = '\0';
    return used != 0;
}

int pkg_tar_parse(FILE *file, EntryList *entries, PkgError *error)
{
    unsigned char header[512];
    PaxOverrides global_pax = {0}, local_pax = {0};
    char long_name[ARCHIVE_PATH_CAP] = "";
    char long_link[ARCHIVE_PATH_CAP] = "";
    int ended = 0;
    while (!ended) {
        char raw_path[ARCHIVE_PATH_CAP], raw_link[ARCHIVE_PATH_CAP];
        char path[ARCHIVE_PATH_CAP], link_target[ARCHIVE_PATH_CAP];
        unsigned char type;
        uint64_t raw_size, size, padded;
        long data_offset;
        if (!read_exact(file, header, sizeof(header)))goto malformed_tar;
        if (all_zero(header, sizeof(header))) {
            unsigned char tail[8192];
            size_t count;
            while ((count = fread(tail, 1, sizeof(tail), file)) != 0)
                if (!all_zero(tail, count))goto malformed_tar;
            if (ferror(file))goto malformed_tar;
            ended = 1;
            continue;
        }
        if (!tar_header_checksum(header)
            || !tar_name(header, raw_path, sizeof(raw_path))
            || !field_string(header + 157, 100, raw_link,
                             sizeof(raw_link))
            || !parse_octal(header + 124, 12, &raw_size))goto malformed_tar;
        type = header[156];
        if (!type)type = '0';
        if (type == 'x' || type == 'g' || type == 'L' || type == 'K') {
            unsigned char *payload = NULL;
            size_t payload_len = 0;
            if (!metadata_payload(file, raw_size, &payload, &payload_len,
                                  error))return 0;
            int ok = 1;
            if (type == 'x')ok = parse_pax(payload, payload_len, &local_pax, error);
            else if (type == 'g')ok = parse_pax(payload, payload_len, &global_pax, error);
            else if (type == 'L')ok = long_name_payload(payload, payload_len,
                                                        long_name,
                                                        sizeof(long_name));
            else ok = long_name_payload(payload, payload_len, long_link,
                                        sizeof(long_link));
            free(payload);
            if (!ok) {
                if (!error || error->code == PKG_ERROR_NONE)
                    archive_error(error, PKG_ERROR_VALUE,
                                  "invalid or oversized tar metadata record");
                return 0;
            }
            continue;
        }
        size = local_pax.has_size ? local_pax.size
               : global_pax.has_size ? global_pax.size : raw_size;
        const char *selected_path = local_pax.has_path ? local_pax.path
                                  : global_pax.has_path ? global_pax.path
                                  : long_name[0] ? long_name : raw_path;
        const char *selected_link = local_pax.has_linkpath
                                    ? local_pax.linkpath
                                    : global_pax.has_linkpath
                                      ? global_pax.linkpath
                                      : long_link[0] ? long_link : raw_link;
        int allow_root = type == '5';
        if (!normalize_member_path(selected_path, path, sizeof(path),
                                   allow_root)) {
            archive_errorf(error, PKG_ERROR_VALUE,
                           "unsafe or invalid archive path: %.180s",
                           selected_path);
            return 0;
        }
        if (!path[0]) {
            if (type != '5') {
                archive_error(error, PKG_ERROR_VALUE,
                              "archive root entry must be a directory");
                return 0;
            }
            reset_local_pax(&local_pax);
            long_name[0] = long_link[0] = '\0';
            continue;
        }
        if (size > ARCHIVE_EXPANDED_CAP || !padded_size(size, &padded)) {
            archive_error(error, PKG_ERROR_VALUE,
                          "tar member exceeds the 1 GiB safety limit");
            return 0;
        }
        ArchiveEntry entry;
        memset(&entry, 0, sizeof(entry));
        entry.size = size;
        uint64_t mode;
        if (!parse_octal(header + 100, 8, &mode))goto malformed_tar;
        entry.mode = (unsigned)(mode & 0777u);
        if (type == '0' || type == '7') {
            entry.type = ARCHIVE_FILE;
        } else if (type == '5') {
            if (size != 0) {
                archive_errorf(error, PKG_ERROR_VALUE,
                               "tar directory has a nonzero size: %s", path);
                return 0;
            }
            entry.type = ARCHIVE_DIRECTORY;
            entry.size = 0;
            padded = 0;
        } else if (type == '2') {
            if (size != 0)goto malformed_tar;
            entry.type = ARCHIVE_SYMLINK;
        } else if (type == '1') {
            if (size != 0)goto malformed_tar;
            entry.type = ARCHIVE_HARDLINK;
        } else {
            archive_error(error, PKG_ERROR_VALUE,
                          "tar archive contains an unsupported special file type");
            return 0;
        }
        if (entry.type == ARCHIVE_FILE) {
            data_offset = ftell(file);
            if (data_offset < 0)goto malformed_tar;
            entry.data_offset = data_offset;
        } else {
            entry.data_offset = -1;
            if ((entry.type == ARCHIVE_SYMLINK
                 || entry.type == ARCHIVE_HARDLINK)
                && !selected_link[0]) {
                archive_errorf(error, PKG_ERROR_VALUE,
                               "archive link '%s' has an empty target", path);
                return 0;
            }
        }
        if (entry.type == ARCHIVE_SYMLINK) {
            char stored_target[ARCHIVE_PATH_CAP];
            char resolved_target[ARCHIVE_PATH_CAP];
            if (!normalize_symlink_target(path, selected_link,
                                          stored_target,
                                          sizeof(stored_target),
                                          resolved_target,
                                          sizeof(resolved_target))) {
                archive_errorf(error, PKG_ERROR_VALUE,
                               "archive symlink '%s' escapes the extraction root",
                               path);
                return 0;
            }
            entry.link_target = copy_string(stored_target);
        } else if (entry.type == ARCHIVE_HARDLINK) {
            if (!normalize_member_path(selected_link, link_target,
                                       sizeof(link_target), 0)) {
                archive_errorf(error, PKG_ERROR_VALUE,
                               "unsafe archive hardlink target for '%s'", path);
                return 0;
            }
            entry.link_target = copy_string(link_target);
        }
        entry.path = copy_string(path);
        if (!entry.path || ((entry.type == ARCHIVE_SYMLINK
                             || entry.type == ARCHIVE_HARDLINK)
                            && !entry.link_target)) {
            free(entry.path);
            free(entry.link_target);
            archive_error(error, PKG_ERROR_MEMORY,
                          "cannot allocate tar member metadata");
            return 0;
        }
        if (!entries_push(entries, &entry)) {
            free(entry.path);
            free(entry.link_target);
            archive_error(error, PKG_ERROR_MEMORY,
                          "tar archive contains too many members");
            return 0;
        }
        if (!skip_bytes(file, padded))goto malformed_tar;
        reset_local_pax(&local_pax);
        long_name[0] = long_link[0] = '\0';
    }
    if (!ended || !entries->len) {
        archive_error(error, PKG_ERROR_VALUE,
                      "tar archive is empty or missing its end marker");
        return 0;
    }
    return 1;
malformed_tar:
    archive_error(error, PKG_ERROR_VALUE, "malformed or truncated tar archive");
    return 0;
}

static int entry_ptr_compare(const void *left, const void *right)
{
    const ArchiveEntry *a = *(ArchiveEntry *const *)left;
    const ArchiveEntry *b = *(ArchiveEntry *const *)right;
    return strcmp(a->path, b->path);
}

static ArchiveEntry *entry_lookup(ArchiveEntry **sorted, size_t count,
                                  const char *path)
{
    size_t low = 0, high = count;
    while (low < high) {
        size_t mid = low + (high - low) / 2;
        int cmp = strcmp(sorted[mid]->path, path);
        if (!cmp)return sorted[mid];
        if (cmp < 0)low = mid + 1;
        else high = mid;
    }
    return NULL;
}

static int path_parents_are_directories(const char *path,
                                        ArchiveEntry **sorted,
                                        size_t count, PkgError *error)
{
    char prefix[ARCHIVE_PATH_CAP];
    size_t length = strlen(path);
    if (length >= sizeof(prefix))return 0;
    memcpy(prefix, path, length + 1);
    for (char *slash = strchr(prefix, '/'); slash;
         slash = strchr(slash + 1, '/')) {
        *slash = '\0';
        ArchiveEntry *parent = entry_lookup(sorted, count, prefix);
        *slash = '/';
        if (parent && parent->type != ARCHIVE_DIRECTORY) {
            archive_errorf(error, PKG_ERROR_VALUE,
                           "archive member has a non-directory parent: %s",
                           path);
            return 0;
        }
    }
    return 1;
}

int pkg_tar_validate(EntryList *entries, ArchiveEntry ***sorted_out,
                     PkgError *error)
{
    ArchiveEntry **sorted = malloc(entries->len * sizeof(*sorted));
    if (!sorted) {
        archive_error(error, PKG_ERROR_MEMORY,
                      "cannot allocate archive member index");
        return 0;
    }
    for (size_t i = 0; i < entries->len; ++i)sorted[i] = &entries->items[i];
    qsort(sorted, entries->len, sizeof(*sorted), entry_ptr_compare);
    for (size_t i = 1; i < entries->len; ++i) {
        if (!strcmp(sorted[i - 1]->path, sorted[i]->path)) {
            if (sorted[i - 1]->type == ARCHIVE_DIRECTORY
                && sorted[i]->type == ARCHIVE_DIRECTORY)continue;
            archive_errorf(error, PKG_ERROR_CONFLICT,
                           "duplicate archive member path: %s",
                           sorted[i]->path);
            free(sorted);
            return 0;
        }
    }
    for (size_t i = 0; i < entries->len; ++i) {
        ArchiveEntry *entry = &entries->items[i];
        if (!path_parents_are_directories(entry->path, sorted,
                                          entries->len, error)) {
            free(sorted);
            return 0;
        }
        if (entry->type == ARCHIVE_HARDLINK) {
            ArchiveEntry *target = entry_lookup(sorted, entries->len,
                                                entry->link_target);
            if (!target || target->type != ARCHIVE_FILE) {
                archive_errorf(error, PKG_ERROR_VALUE,
                               "archive hardlink target is not a regular file: %s",
                               entry->link_target);
                free(sorted);
                return 0;
            }
        } else if (entry->type == ARCHIVE_SYMLINK) {
            char raw_target[ARCHIVE_PATH_CAP];
            char resolved[ARCHIVE_PATH_CAP];
            if (!normalize_symlink_target(entry->path, entry->link_target,
                                          raw_target, sizeof(raw_target),
                                          resolved, sizeof(resolved))) {
                archive_errorf(error, PKG_ERROR_VALUE,
                               "unsafe archive symlink target: %s",
                               entry->link_target);
                free(sorted);
                return 0;
            }
            if (resolved[0]) {
                ArchiveEntry *target = entry_lookup(sorted, entries->len,
                                                    resolved);
                if (target && (target->type == ARCHIVE_SYMLINK
                               || target->type == ARCHIVE_HARDLINK)) {
                    archive_errorf(error, PKG_ERROR_VALUE,
                                   "archive symlink may not target another link: %s",
                                   entry->path);
                    free(sorted);
                    return 0;
                }
                if (!path_parents_are_directories(resolved, sorted,
                                                  entries->len, error)) {
                    free(sorted);
                    return 0;
                }
            }
        }
    }
    *sorted_out = sorted;
    return 1;
}

