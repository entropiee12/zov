/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 entropiee and contributors
 */

#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "pkg.h"
#include "../lib/std/zov_compat.h"

#include <ctype.h>
#include <errno.h>
#include <stdarg.h>

enum { LOCK_NONE, LOCK_CANONICAL, LOCK_LEGACY };

static void set_error(PkgError *e, PkgErrorCode code, size_t line,
                      const char *fmt, ...)
{
    if (!e)return;
    e->code = code;
    e->line = line;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(e->message, sizeof(e->message), fmt, ap);
    va_end(ap);
}

static int scheme_is_file(const char *text, size_t length)
{
    static const char name[] = "file";
    if (length != sizeof(name) - 1)return 0;
    for (size_t i = 0; i < length; ++i)
        if (tolower((unsigned char)text[i]) != name[i])return 0;
    return 1;
}

int pkg_lock_redact_url(const char *url, char *out, size_t cap)
{
    static const char fallback[] = "redacted-url";
    size_t length = 0, colon = 0, scheme_length, used = 0;
    const char *authority, *authority_end, *host, *end;
    if (!url || !out || !cap)return 0;
    while (length < 4096 && url[length])length++;
    if (length == 4096)goto malformed;
    while (colon < length && url[colon] != ':') {
        unsigned char c = (unsigned char)url[colon];
        if (!(isalpha(c) || (colon && (isdigit(c) || c == '+' || c == '.' || c == '-'))))
            break;
        colon++;
    }
    if (!colon || colon >= length || url[colon] != ':'
        || colon + 2 >= length || url[colon + 1] != '/'
        || url[colon + 2] != '/')goto malformed;
    scheme_length = colon;
    authority = url + colon + 3;
    end = url + length;
    for (const char *p = authority; p < end; ++p)
        if (*p == '?' || *p == '#') { end = p; break; }
    authority_end = authority;
    while (authority_end < end && *authority_end != '/')authority_end++;
    host = authority;
    for (const char *p = authority; p < authority_end; ++p)
        if (*p == '@')host = p + 1;
    if (host == authority_end
        && !(scheme_is_file(url, scheme_length) && host == authority))
        goto malformed;
    for (const char *p = url; p < end; ++p)
        if ((unsigned char)*p < 0x20 || *p == 0x7f)goto malformed;
    if (scheme_length + 3 >= cap)goto malformed;
    memcpy(out, url, scheme_length);
    used = scheme_length;
    out[used++] = ':';
    out[used++] = '/';
    out[used++] = '/';
    size_t host_len = (size_t)(authority_end - host);
    if (host_len >= cap - used)goto malformed;
    memcpy(out + used, host, host_len);
    used += host_len;
    size_t path_len = (size_t)(end - authority_end);
    if (path_len >= cap - used)goto malformed;
    memcpy(out + used, authority_end, path_len);
    used += path_len;
    out[used] = '\0';
    return 1;

malformed:
    if (sizeof(fallback) > cap)return 0;
    memcpy(out, fallback, sizeof(fallback));
    return 1;
}

void pkg_lock_free(PkgLock *lock)
{
    if (!lock)return;
    free(lock->packages.items);
    memset(lock, 0, sizeof(*lock));
}

static int decode_string(const char *s, char *out, size_t cap)
{
    size_t n = 0;
    if (*s++ != '"')return 0;
    while (*s && *s != '"') {
        unsigned char c = (unsigned char)*s++;
        int escaped = 0;
        if (c == '\\') {
            escaped = 1;
            c = (unsigned char)*s++;
            switch (c) {
            case 'b': c = '\b'; break; case 't': c = '\t'; break;
            case 'n': c = '\n'; break; case 'f': c = '\f'; break;
            case 'r': c = '\r'; break; case '"': case '\\': break;
            default: return 0;
            }
        }
        if ((c < 0x20 && !escaped) || n + 1 >= cap)return 0;
        out[n++] = (char)c;
    }
    if (*s++ != '"')return 0;
    while (*s == ' ' || *s == '\t' || *s == '\r')s++;
    if (*s && *s != '#')return 0;
    out[n] = '\0';
    return 1;
}

static int copy_checked(char *dst, size_t cap, const char *src)
{
    size_t n = strlen(src);
    if (n >= cap)return 0;
    memcpy(dst, src, n + 1);
    return 1;
}

static unsigned int field_bit(const char *key)
{
    static const char *const keys[] = {
        "id", "parent_id", "name", "version", "source", "path", "git",
        "rev", "commit", "url", "sha256", "checksum", "legacy_checksum",
        "cached_path", "legacy_cached_path"
    };
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++)
        if (strcmp(key, keys[i]) == 0)
            return 1u << (i < 11 ? i : i <= 12 ? 11 : 12);
    return 0;
}

static int string_field(PkgLockEntry *p, const char *key, const char *value)
{
#define FIELD(k, f) if (strcmp(key, k) == 0) return decode_string(value, p->f, sizeof(p->f))
    FIELD("id", id); FIELD("parent_id", parent_id); FIELD("name", name);
    FIELD("version", version); FIELD("path", path); FIELD("git", git);
    FIELD("rev", rev); FIELD("commit", commit); FIELD("url", url);
    FIELD("sha256", sha256); FIELD("checksum", legacy_checksum);
    FIELD("legacy_checksum", legacy_checksum);
    FIELD("cached_path", legacy_cached_path);
    FIELD("legacy_cached_path", legacy_cached_path);
#undef FIELD
    if (strcmp(key, "source") == 0) {
        char source[16];
        if (!decode_string(value, source, sizeof(source)))return 0;
        if (strcmp(source, "path") == 0)p->source_type = PKG_DEP_SOURCE_PATH;
        else if (strcmp(source, "git") == 0)p->source_type = PKG_DEP_SOURCE_GIT;
        else if (strcmp(source, "url") == 0)p->source_type = PKG_DEP_SOURCE_URL;
        else return 0;
        return 1;
    }
    return -1;
}

static int set_legacy_source(PkgLockEntry *p, const char *value)
{
    char source[1100];
    if (!decode_string(value, source, sizeof(source)))return 0;
    if (strncmp(source, "path:", 5) == 0) {
        p->source_type = PKG_DEP_SOURCE_PATH;
        return copy_checked(p->legacy_cached_path, sizeof(p->legacy_cached_path), source + 5);
    }
    if (strncmp(source, "git:", 4) == 0) {
        char *at = strrchr(source + 4, '@');
        if (!at || at == source + 4 || !at[1])return 0;
        *at++ = '\0';
        p->source_type = PKG_DEP_SOURCE_GIT;
        return copy_checked(p->git, sizeof(p->git), source + 4)
               && copy_checked(p->rev, sizeof(p->rev), at);
    }
    return 0;
}

static int valid_sha(const char *s)
{
    if (strlen(s) != 64)return 0;
    for (size_t i = 0; i < 64; i++)
        if (!isxdigit((unsigned char)s[i]))return 0;
    return 1;
}

static int valid_git_commit(const char *s)
{
    size_t n = strlen(s);
    if (n != 40 && n != 64)return 0;
    for (size_t i = 0; i < n; i++)
        if (!isxdigit((unsigned char)s[i]))return 0;
    return 1;
}

static int validate_entry(const PkgLockEntry *p, int canonical,
                          PkgError *e, size_t line)
{
    if (!p->name[0] || !p->source_type) {
        set_error(e, PKG_ERROR_VALUE, line,
                  "lock package requires name and a supported source");
        return 0;
    }
    if (canonical && (!p->id[0] || !p->parent_id[0])) {
        set_error(e, PKG_ERROR_VALUE, line,
                  "canonical lock package requires id and parent_id");
        return 0;
    }
    if (canonical && (p->legacy_checksum[0] || p->legacy_cached_path[0])) {
        set_error(e, PKG_ERROR_VALUE, line,
                  "canonical lock package cannot contain legacy-only fields");
        return 0;
    }
    if (p->source_type == PKG_DEP_SOURCE_PATH) {
        if (canonical && (!p->path[0] || p->git[0] || p->rev[0]
                          || p->commit[0] || p->url[0] || p->sha256[0])) {
            set_error(e, PKG_ERROR_VALUE, line,
                      "path source requires path and forbids unrelated source fields");
            return 0;
        }
        if (canonical && (p->path[0] == '/' || p->path[0] == '\\'
                          || (isalpha((unsigned char)p->path[0]) && p->path[1] == ':'))) {
            set_error(e, PKG_ERROR_VALUE, line, "path source must be relative to its parent manifest");
            return 0;
        }
    } else if (p->source_type == PKG_DEP_SOURCE_GIT) {
        if (!p->git[0] || (canonical && !valid_git_commit(p->commit))
            || p->url[0] || p->path[0] || (canonical && p->sha256[0])) {
            set_error(e, PKG_ERROR_VALUE, line,
                      "git source requires git and immutable commit fields; "
                      "unrelated source fields are forbidden");
            return 0;
        }
    } else if (p->source_type == PKG_DEP_SOURCE_URL) {
        if (!p->url[0] || !valid_sha(p->sha256) || p->git[0] || p->path[0]
            || (canonical && (p->rev[0] || p->commit[0]))) {
            set_error(e, PKG_ERROR_VALUE, line,
                      "url source requires url and a 64-digit sha256; "
                      "unrelated source fields are forbidden");
            return 0;
        }
    }
    return 1;
}

static int validate_lock(const PkgLock *lock, PkgError *e)
{
    if (lock->schema_version != 1) {
        set_error(e, PKG_ERROR_VALUE, 0, "unsupported lock_version (expected 1)");
        return 0;
    }
    for (size_t i = 0; i < lock->packages.len; i++) {
        const PkgLockEntry *p = &lock->packages.items[i];
        if (!validate_entry(p, 1, e, 0))return 0;
        int parent_found = strcmp(p->parent_id, "root") == 0;
        for (size_t j = 0; j < lock->packages.len; j++) {
            const PkgLockEntry *q = &lock->packages.items[j];
            if (i != j && strcmp(p->id, q->id) == 0) {
                set_error(e, PKG_ERROR_DUPLICATE, 0, "duplicate lock package id '%s'", p->id);
                return 0;
            }
            if (strcmp(p->parent_id, q->id) == 0)parent_found = 1;
        }
        if (!parent_found) {
            set_error(e, PKG_ERROR_VALUE, 0, "unknown parent_id '%s'", p->parent_id);
            return 0;
        }
        const char *parent = p->parent_id;
        for (size_t depth = 0; strcmp(parent, "root") != 0; depth++) {
            if (depth >= lock->packages.len) {
                set_error(e, PKG_ERROR_VALUE, 0, "cycle in lock package parents at '%s'", p->id);
                return 0;
            }
            const PkgLockEntry *cursor = NULL;
            for (size_t j = 0; j < lock->packages.len; j++)
                if (strcmp(lock->packages.items[j].id,
                           parent) == 0) {
                    cursor = &lock->packages.items[j];
                    break;
                }
            if (!cursor)break;
            parent = cursor->parent_id;
        }
    }
    return 1;
}

int pkg_lock_load(PkgLock *lock, const char *path, PkgError *error)
{
    FILE *f;
    char linebuf[2048];
    size_t line = 0;
    int section = LOCK_NONE, canonical = 0, saw_version = 0, legacy_style = 0;
    DA(unsigned int) seen_fields = {0};
    PkgLock parsed;
    memset(&parsed, 0, sizeof(parsed));
    if (error)memset(error, 0, sizeof(*error));
    if (!lock || !path || !(f = fopen(path, "rb"))) {
        set_error(error, PKG_ERROR_IO, 0, "cannot open lockfile '%s': %s",
                  path ? path : "(null)", strerror(errno));
        return -1;
    }
    while (fgets(linebuf, sizeof(linebuf), f)) {
        char *s = linebuf, *eq, *end;
        line++;
        if (!strchr(linebuf, '\n') && !feof(f)) {
            set_error(error, PKG_ERROR_SYNTAX, line, "lockfile line is too long");
            goto fail;
        }
        while (*s == ' ' || *s == '\t')s++;
        end = s + strlen(s);
        while (end > s && (end[-1] == '\n' || end[-1] == '\r' || end[-1] == ' ' || end[-1] == '\t'))*--end = '\0';
        if (!*s || *s == '#')continue;
        if (strcmp(s, "[[package]]") == 0) {
            if (legacy_style == 2) {
                set_error(error, PKG_ERROR_SYNTAX, line, "cannot mix lock record styles");
                goto fail;
            }
            legacy_style = 1;
            PkgLockEntry zero;
            memset(&zero, 0, sizeof(zero));
            da_push(&parsed.packages, zero);
            da_push(&seen_fields, 0u);
            section = LOCK_CANONICAL;
            continue;
        }
        if (strcmp(s, "[lock]") == 0) {
            if (saw_version || legacy_style == 1) {
                set_error(error, PKG_ERROR_SYNTAX, line, "cannot mix lock record styles");
                goto fail;
            }
            legacy_style = 2;
            PkgLockEntry zero;
            memset(&zero, 0, sizeof(zero));
            da_push(&parsed.packages, zero);
            da_push(&seen_fields, 0u);
            section = LOCK_LEGACY;
            continue;
        }
        eq = strchr(s, '=');
        if (!eq) {
            set_error(error, PKG_ERROR_SYNTAX, line, "expected key = value");
            goto fail;
        }
        *eq++ = '\0';
        end = s + strlen(s);
        while (end > s && isspace((unsigned char)end[-1]))*--end = '\0';
        while (*eq == ' ' || *eq == '\t')eq++;
        if (section == LOCK_NONE && strcmp(s, "lock_version") == 0) {
            if (saw_version) {
                set_error(error, PKG_ERROR_DUPLICATE, line, "duplicate lock_version");
                goto fail;
            }
            if (strcmp(eq, "1") != 0) {
                set_error(error, PKG_ERROR_VALUE, line, "unsupported lock_version");
                goto fail;
            }
            saw_version = canonical = 1;
            parsed.schema_version = 1;
            continue;
        }
        if (section == LOCK_NONE || parsed.packages.len == 0) {
            set_error(error, PKG_ERROR_SYNTAX, line, "key outside a package record");
            goto fail;
        }
        PkgLockEntry *p = &parsed.packages.items[parsed.packages.len - 1];
        unsigned int bit = field_bit(s);
        if (bit && (seen_fields.items[seen_fields.len - 1] & bit)) {
            set_error(error, PKG_ERROR_DUPLICATE, line, "duplicate lock field '%s'", s);
            goto fail;
        }
        int field;
        if (section == LOCK_LEGACY && strcmp(s, "source") == 0) {
            char source[1100];
            if (!decode_string(eq, source, sizeof(source)))field = 0;
            else if (strncmp(source, "path:", 5) == 0
                     || strncmp(source, "git:", 4) == 0)
                field = set_legacy_source(p, eq);
            else field = string_field(p, s, eq);
        } else field = string_field(p, s, eq);
        if (field == -1 && strcmp(s, "checksum") == 0)field = decode_string(eq, p->legacy_checksum, sizeof(p->legacy_checksum));
        if (field <= 0) {
            set_error(error, field == 0 ? PKG_ERROR_SYNTAX : PKG_ERROR_SYNTAX,
                      line, "invalid or unsupported lock field '%s'", s);
            goto fail;
        }
        if (bit)seen_fields.items[seen_fields.len - 1] |= bit;
    }
    if (ferror(f)) {
        set_error(error, PKG_ERROR_IO, line, "error reading lockfile: %s", strerror(errno));
        goto fail;
    }
    fclose(f);
    if (saw_version) {
        if (!canonical)goto fail_closed;
        for (size_t i = 0; i < parsed.packages.len; i++)
            if (!validate_entry(&parsed.packages.items[i], 1, error, 0))goto fail_closed;
        if (!validate_lock(&parsed, error))goto fail_closed;
    } else {
        parsed.schema_version = 0; /* recognized legacy data; not canonicalized in place */
        for (size_t i = 0; i < parsed.packages.len; i++) {
            PkgLockEntry *p = &parsed.packages.items[i];
            if (legacy_style == 1 && p->source_type == PKG_DEP_SOURCE_PATH
                && p->path[0]) {
                if (!copy_checked(p->legacy_cached_path,
                                  sizeof(p->legacy_cached_path), p->path)) {
                    set_error(error, PKG_ERROR_VALUE, 0,
                              "legacy cached path exceeds the lock API limit");
                    goto fail_closed;
                }
                p->path[0] = '\0';
            }
            if (!validate_entry(&parsed.packages.items[i], 0, error, 0))goto fail_closed;
        }
    }
    *lock = parsed;
    free(seen_fields.items);
    return 0;
fail:
    fclose(f);
fail_closed:
    pkg_lock_free(&parsed);
    free(seen_fields.items);
    return -1;
}

static int put_quoted(FILE *f, const char *s)
{
    if (fputc('"', f) == EOF)return 0;
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') { if (fputc('\\', f) == EOF)return 0; }
        if (c == '\b') { if (fputs("\\b", f) == EOF)return 0; }
        else if (c == '\t') { if (fputs("\\t", f) == EOF)return 0; }
        else if (c == '\n') { if (fputs("\\n", f) == EOF)return 0; }
        else if (c == '\f') { if (fputs("\\f", f) == EOF)return 0; }
        else if (c == '\r') { if (fputs("\\r", f) == EOF)return 0; }
        else if (c != '\b' && c != '\t' && c != '\n' && c != '\f'
                 && c != '\r' && (c < 0x20 || c == 0x7f))return 0;
        else if (c != '\b' && c != '\t' && c != '\n' && c != '\f'
                 && c != '\r' && fputc(c, f) == EOF)return 0;
    }
    return fputc('"', f) != EOF;
}

static int write_field(FILE *f, const char *key, const char *value)
{
    if (fprintf(f, "%s = ", key) < 0 || !put_quoted(f, value))return 0;
    return fputc('\n', f) != EOF;
}

static int write_canonical(FILE *f, const PkgLock *lock)
{
    if (fputs("# Generated by zov pkg. Do not edit manually.\nlock_version = 1\n", f) == EOF)return 0;
    for (size_t i = 0; i < lock->packages.len; i++) {
        const PkgLockEntry *p = &lock->packages.items[i];
        const char *source = p->source_type == PKG_DEP_SOURCE_PATH ? "path"
                           : p->source_type == PKG_DEP_SOURCE_GIT ? "git" : "url";
        if (fputs("\n[[package]]\n", f) == EOF
            || !write_field(f, "id", p->id)
            || !write_field(f, "parent_id", p->parent_id)
            || !write_field(f, "name", p->name)
            || !write_field(f, "source", source))return 0;
        if (p->version[0] && !write_field(f, "version", p->version))return 0;
        if (p->source_type == PKG_DEP_SOURCE_PATH) {
            if (!write_field(f, "path", p->path))return 0;
        } else if (p->source_type == PKG_DEP_SOURCE_GIT) {
            if (!write_field(f, "git", p->git)
                || (p->rev[0] && !write_field(f, "rev", p->rev))
                || !write_field(f, "commit", p->commit))return 0;
        } else {
            char safe_url[sizeof(p->url)];
            if (!pkg_lock_redact_url(p->url, safe_url, sizeof(safe_url))
                || !write_field(f, "url", safe_url)
                || !write_field(f, "sha256", p->sha256))return 0;
        }
    }
    return !ferror(f);
}

int pkg_lock_write_atomic(const PkgLock *lock, const char *path, PkgError *error)
{
    char temp[1024];
    size_t n;
    int fd = -1, ok = 0;
    FILE *f = NULL;
    if (error)memset(error, 0, sizeof(*error));
    if (!lock || !path || !validate_lock(lock, error))return -1;
    n = strlen(path);
    if (n + sizeof(".tmp-XXXXXX") > sizeof(temp)) {
        set_error(error, PKG_ERROR_VALUE, 0, "lockfile path is too long");
        return -1;
    }
    memcpy(temp, path, n);
    memcpy(temp + n, ".tmp-XXXXXX", sizeof(".tmp-XXXXXX"));
    fd = zov_mkstemp(temp);
    if (fd < 0) {
        set_error(error, PKG_ERROR_IO, 0, "cannot create lockfile temporary: %s", strerror(errno));
        return -1;
    }
#ifdef _WIN32
    f = _fdopen(fd, "wb");
#else
    f = fdopen(fd, "wb");
#endif
    if (!f) {
        set_error(error, PKG_ERROR_IO, 0, "cannot open lockfile temporary stream: %s", strerror(errno));
        zov_close(fd);
        goto done;
    }
    if (!write_canonical(f, lock) || fflush(f) != 0) {
        set_error(error, PKG_ERROR_IO, 0, "cannot write lockfile: %s", strerror(errno));
        goto close_stream;
    }
    if (fclose(f) != 0) {
        f = NULL;
        set_error(error, PKG_ERROR_IO, 0, "cannot close lockfile: %s", strerror(errno));
        goto done;
    }
    f = NULL;
    if (zov_fs_rename(temp, path) != 0) {
        set_error(error, PKG_ERROR_IO, 0, "cannot replace lockfile: %s", strerror(errno));
        goto done;
    }
    ok = 1;
    goto done;
close_stream:
    (void)fclose(f);
    f = NULL;
done:
    if (f)(void)fclose(f);
    if (!ok)(void)zov_unlink(temp);
    return ok ? 0 : -1;
}
