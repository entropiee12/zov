/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 entropiee and contributors
 */

#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "pkg.h"
#include "platform.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

typedef enum PkgSection {
    SEC_NONE = 0,
    SEC_PACKAGE,
    SEC_DEPS,
    SEC_CLIBS,
} PkgSection;

static int copy_checked(char *dst, size_t cap, const char *src)
{
    size_t len = strlen(src);
    if (cap == 0 || len >= cap)
        return 0;
    memcpy(dst, src, len + 1);
    return 1;
}

static int safe_identifier_segment(const char *name)
{
    const unsigned char *p = (const unsigned char *)name;
    if (!name || !*name || strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
        return 0;
    for (; *p; ++p)
        if (*p == '/' || *p == '\\' || *p == ':')
            return 0;
    return 1;
}

static void pkg_error_set(PkgError *error, PkgErrorCode code, size_t line,
                          const char *fmt, ...)
{
    if (!error)
        return;
    error->code = code;
    error->line = line;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(error->message, sizeof(error->message), fmt, ap);
    va_end(ap);
}

static char *dup_str(const char *s)
{
    char *d = malloc(strlen(s) + 1);
    if (!d)
        fatal("out of memory");
    strcpy(d, s);
    return d;
}

static char *trim(char **ps, char *end)
{
    char *s = *ps;
    while (s < end && (*s == ' ' || *s == '\t' || *s == '\r'))
        s++;
    while (end > s && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r'))
        end--;
    *end = '\0';
    *ps = s;
    return end;
}

static int only_space(char *s, char *end)
{
    while (s < end && (*s == ' ' || *s == '\t' || *s == '\r'))
        s++;
    return s == end;
}

static int hex_digit(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

static int append_utf8(char *out, size_t outcap, size_t *n, unsigned long cp)
{
    unsigned char bytes[4];
    size_t len;
    if (cp <= 0x7f) {
        bytes[0] = (unsigned char)cp;
        len = 1;
    } else if (cp <= 0x7ff) {
        bytes[0] = (unsigned char)(0xc0 | (cp >> 6));
        bytes[1] = (unsigned char)(0x80 | (cp & 0x3f));
        len = 2;
    } else if (cp <= 0xffff && !(cp >= 0xd800 && cp <= 0xdfff)) {
        bytes[0] = (unsigned char)(0xe0 | (cp >> 12));
        bytes[1] = (unsigned char)(0x80 | ((cp >> 6) & 0x3f));
        bytes[2] = (unsigned char)(0x80 | (cp & 0x3f));
        len = 3;
    } else if (cp <= 0x10ffff) {
        bytes[0] = (unsigned char)(0xf0 | (cp >> 18));
        bytes[1] = (unsigned char)(0x80 | ((cp >> 12) & 0x3f));
        bytes[2] = (unsigned char)(0x80 | ((cp >> 6) & 0x3f));
        bytes[3] = (unsigned char)(0x80 | (cp & 0x3f));
        len = 4;
    } else {
        return 0;
    }
    if (*n + len >= outcap)
        return 0;
    memcpy(out + *n, bytes, len);
    *n += len;
    return 1;
}

static int raw_utf8_char(char *s, char *end, size_t *len,
                         unsigned long *codepoint)
{
    unsigned char lead = (unsigned char)*s;
    unsigned long cp;
    size_t n;
    if (lead < 0x80) {
        n = 1;
        cp = lead;
    } else if (lead >= 0xc2 && lead <= 0xdf) {
        n = 2;
        cp = lead & 0x1f;
    } else if (lead >= 0xe0 && lead <= 0xef) {
        n = 3;
        cp = lead & 0x0f;
    } else if (lead >= 0xf0 && lead <= 0xf4) {
        n = 4;
        cp = lead & 0x07;
    } else {
        return 0;
    }
    if ((size_t)(end - s) < n)
        return 0;
    for (size_t i = 1; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if ((c & 0xc0) != 0x80)
            return 0;
        cp = (cp << 6) | (c & 0x3f);
    }
    if ((n == 2 && cp < 0x80) || (n == 3 && cp < 0x800)
        || (n == 4 && cp < 0x10000) || (cp >= 0xd800 && cp <= 0xdfff)
        || cp > 0x10ffff)
        return 0;
    *len = n;
    *codepoint = cp;
    return 1;
}

static int parse_quoted(char **pv, char *end, char *out, size_t outcap)
{
    char *s = *pv;
    end = trim(&s, end);
    if (s == end || *s != '"')
        return 0;
    s++;
    size_t n = 0;
    while (s < end && *s != '"') {
        if (n + 1 >= outcap)
            return 0;
        if (*s == '\\') {
            s++;
            if (s == end)
                return 0;
            if (*s == 'u' || *s == 'U') {
                size_t digits = *s == 'u' ? 4 : 8;
                unsigned long cp = 0;
                s++;
                for (size_t i = 0; i < digits; i++) {
                    int d;
                    if (s == end || (d = hex_digit(*s)) < 0)
                        return 0;
                    cp = (cp << 4) | (unsigned long)d;
                    s++;
                }
                if (cp == 0 || (cp >= 0xd800 && cp <= 0xdfff))
                    return 0;
                if (!append_utf8(out, outcap, &n, cp))
                    return 0;
                continue;
            }
            switch (*s) {
            case 'b': out[n++] = '\b'; break;
            case 't': out[n++] = '\t'; break;
            case 'n': out[n++] = '\n'; break;
            case 'f': out[n++] = '\f'; break;
            case 'r': out[n++] = '\r'; break;
            case '"': out[n++] = '"'; break;
            case '\\': out[n++] = '\\'; break;
            default: return 0;
            }
            s++;
        } else {
            size_t len;
            unsigned long cp;
            if (!raw_utf8_char(s, end, &len, &cp)
                || (cp < 0x20 && cp != '\t')
                || (cp >= 0x7f && cp <= 0x9f)
                || n + len >= outcap)
                return 0;
            memcpy(out + n, s, len);
            n += len;
            s += len;
        }
    }
    if (s == end)
        return 0;
    out[n] = '\0';
    *pv = s + 1;
    return 1;
}

static char *find_comment(char *line, char *end)
{
    int quoted = 0;
    int escaped = 0;
    for (char *s = line; s < end; s++) {
        if (quoted && escaped) {
            escaped = 0;
            continue;
        }
        if (quoted && *s == '\\') {
            escaped = 1;
            continue;
        }
        if (*s == '"') {
            quoted = !quoted;
            continue;
        }
        if (!quoted && *s == '#')
            return s;
    }
    return end;
}

typedef DA(char *) StrPtrList;

/* ["a", "b"] -> malloc'd string list */
static int parse_str_array(char **pv, char *end, StrPtrList *out)
{
    char *s = *pv;
    end = trim(&s, end);
    if (s == end || *s != '[')
        return 0;
    s++;
    while (s < end && (*s == ' ' || *s == '\t' || *s == '\r'))
        s++;
    if (s < end && *s == ']') {
        s++;
        if (!only_space(s, end))
            return 0;
        *pv = s;
        return 1;
    }
    for (;;) {
        char tmp[512];
        if (!parse_quoted(&s, end, tmp, sizeof(tmp)))
            return 0;
        da_push(out, dup_str(tmp));
        while (s < end && (*s == ' ' || *s == '\t' || *s == '\r'))
            s++;
        if (s < end && *s == ']') {
            s++;
            if (!only_space(s, end))
                return 0;
            *pv = s;
            return 1;
        }
        if (s == end || *s != ',')
            return 0;
        s++;
        while (s < end && (*s == ' ' || *s == '\t' || *s == '\r'))
            s++;
        if (s < end && *s == ']') {
            s++;
            if (!only_space(s, end))
                return 0;
            *pv = s;
            return 1;
        }
    }
}

/* { path = "..", git = "..." } -> dep fields */
static int parse_dep_table(char *s, char *end, PkgDep *dep, PkgError *error,
                           size_t line_number)
{
    unsigned int seen_fields = 0;
    while (s < end) {
        while (s < end && (*s == ' ' || *s == '\t' || *s == '\r'))
            s++;
        if (s < end && *s == '}') {
            if (dep->source_type == PKG_DEP_SOURCE_UNSPECIFIED) {
                pkg_error_set(error, PKG_ERROR_VALUE, line_number,
                              "dependency '%s' must declare a source",
                              dep->name);
                return 0;
            }
            /* Validate presence, including empty values, after reading the
             * whole table so field order does not affect the result. */
            unsigned int incompatible = 0;
            if (dep->source_type == PKG_DEP_SOURCE_PATH)
                incompatible = seen_fields & ((1u << 3) | (1u << 4));
            else if (dep->source_type == PKG_DEP_SOURCE_GIT)
                incompatible = seen_fields & (1u << 4);
            else if (dep->source_type == PKG_DEP_SOURCE_URL)
                incompatible = seen_fields & (1u << 3);
            if (incompatible) {
                pkg_error_set(error, PKG_ERROR_CONFLICT, line_number,
                              "dependency '%s' field '%s' conflicts with its source",
                              dep->name, (incompatible & (1u << 3)) ? "rev/tag" : "sha256");
                return 0;
            }
            s++;
            if (!only_space(s, end)) {
                pkg_error_set(error, PKG_ERROR_SYNTAX, line_number,
                              "dependency '%s' has trailing inline table content",
                              dep->name);
                return 0;
            }
            return 1;
        }
        if (s >= end) {
            pkg_error_set(error, PKG_ERROR_SYNTAX, line_number,
                          "dependency '%s' has an unterminated inline table",
                          dep->name);
            return 0;
        }
        char *keq = memchr(s, '=', (size_t)(end - s));
        if (!keq) {
            pkg_error_set(error, PKG_ERROR_SYNTAX, line_number,
                          "dependency '%s' has a malformed inline table",
                          dep->name);
            return 0;
        }
        char *ks = s;
        char *ke = keq;
        trim(&ks, ke);
        *ke = '\0';
        unsigned int field_bit = 0;
        if (strcmp(ks, "path") == 0)
            field_bit = 1u << 0;
        else if (strcmp(ks, "git") == 0)
            field_bit = 1u << 1;
        else if (strcmp(ks, "url") == 0)
            field_bit = 1u << 2;
        else if (strcmp(ks, "rev") == 0 || strcmp(ks, "tag") == 0)
            field_bit = 1u << 3;
        else if (strcmp(ks, "sha256") == 0)
            field_bit = 1u << 4;
        if (!field_bit) {
            pkg_error_set(error, PKG_ERROR_VALUE, line_number,
                          "dependency '%s' has unknown field '%s'",
                          dep->name, ks);
            return 0;
        }
        if (field_bit && (seen_fields & field_bit)) {
            pkg_error_set(error, PKG_ERROR_DUPLICATE, line_number,
                          "dependency '%s' has duplicate field '%s'",
                          dep->name, ks);
            return 0;
        }
        seen_fields |= field_bit;
        char tmp[512];
        char *v = keq + 1;
        if (!parse_quoted(&v, end, tmp, sizeof(tmp))) {
            pkg_error_set(error, PKG_ERROR_VALUE, line_number,
                          "dependency '%s' field '%s' must be a string",
                          dep->name, ks);
            return 0;
        }
        if (strcmp(ks, "path") == 0 || strcmp(ks, "git") == 0
            || strcmp(ks, "url") == 0) {
            if (dep->source_type != PKG_DEP_SOURCE_UNSPECIFIED) {
                pkg_error_set(error, PKG_ERROR_CONFLICT, line_number,
                              "dependency '%s' declares multiple sources",
                              dep->name);
                return 0;
            }
        }
        if (strcmp(ks, "path") == 0) {
            dep->source_type = PKG_DEP_SOURCE_PATH;
            if (!copy_checked(dep->path, sizeof(dep->path), tmp)) {
                pkg_error_set(error, PKG_ERROR_VALUE, line_number,
                              "dependency '%s' path exceeds the %zu-byte limit",
                              dep->name, sizeof(dep->path) - 1);
                return 0;
            }
        }
        if (strcmp(ks, "git") == 0) {
            dep->source_type = PKG_DEP_SOURCE_GIT;
            if (!copy_checked(dep->git, sizeof(dep->git), tmp)) {
                pkg_error_set(error, PKG_ERROR_VALUE, line_number,
                              "dependency '%s' git URL exceeds the %zu-byte limit",
                              dep->name, sizeof(dep->git) - 1);
                return 0;
            }
        }
        if (strcmp(ks, "rev") == 0 || strcmp(ks, "tag") == 0) {
            if (!copy_checked(dep->rev, sizeof(dep->rev), tmp)) {
                pkg_error_set(error, PKG_ERROR_VALUE, line_number,
                              "dependency '%s' revision exceeds the %zu-byte limit",
                              dep->name, sizeof(dep->rev) - 1);
                return 0;
            }
        }
        if (strcmp(ks, "url") == 0) {
            dep->source_type = PKG_DEP_SOURCE_URL;
            if (!copy_checked(dep->url, sizeof(dep->url), tmp)) {
                pkg_error_set(error, PKG_ERROR_VALUE, line_number,
                              "dependency '%s' archive URL exceeds the %zu-byte limit",
                              dep->name, sizeof(dep->url) - 1);
                return 0;
            }
        }
        if (strcmp(ks, "sha256") == 0) {
            if (!copy_checked(dep->sha256, sizeof(dep->sha256), tmp)) {
                pkg_error_set(error, PKG_ERROR_VALUE, line_number,
                              "dependency '%s' sha256 exceeds the %zu-byte limit",
                              dep->name, sizeof(dep->sha256) - 1);
                return 0;
            }
        }
        s = v;
        while (s < end && (*s == ' ' || *s == '\t' || *s == '\r'))
            s++;
        if (s < end && *s == ',') {
            s++;
            char *next = s;
            while (next < end && (*next == ' ' || *next == '\t' || *next == '\r'))
                next++;
            if (next == end || *next == '}' || *next == ',') {
                pkg_error_set(error, PKG_ERROR_SYNTAX, line_number,
                              "dependency '%s' has an empty inline table field",
                              dep->name);
                return 0;
            }
        } else if (s < end && *s != '}') {
            pkg_error_set(error, PKG_ERROR_SYNTAX, line_number,
                          "dependency '%s' inline table fields must be comma-separated",
                          dep->name);
            return 0;
        }
    }
    pkg_error_set(error, PKG_ERROR_SYNTAX, line_number,
                  "dependency '%s' has an unterminated inline table",
                  dep->name);
    return 0;
}

static void section_from_name(const char *name, PkgSection *sec)
{
    if (strcmp(name, "package") == 0)
        *sec = SEC_PACKAGE;
    else if (strcmp(name, "dependencies") == 0)
        *sec = SEC_DEPS;
    else if (strcmp(name, "c-libraries") == 0)
        *sec = SEC_CLIBS;
    else
        *sec = SEC_NONE;
}

int pkg_load(Pkg *p, const char *toml_path, PkgError *error)
{
    memset(p, 0, sizeof(*p));
    if (error)
        memset(error, 0, sizeof(*error));
    FILE *f = fopen(toml_path, "rb");
    if (!f) {
        pkg_error_set(error, PKG_ERROR_IO, 0, "cannot open manifest '%s': %s",
                      toml_path, strerror(errno));
        return 1;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        pkg_error_set(error, PKG_ERROR_IO, 0, "cannot seek manifest '%s': %s",
                      toml_path, strerror(errno));
        fclose(f);
        return 1;
    }
    long n = ftell(f);
    if (n < 0) {
        pkg_error_set(error, PKG_ERROR_IO, 0,
                      "cannot read manifest size '%s': %s",
                      toml_path, strerror(errno));
        fclose(f);
        return 1;
    }
    rewind(f);
    char *text = malloc((size_t)n + 2);
    if (!text) {
        pkg_error_set(error, PKG_ERROR_MEMORY, 0,
                      "out of memory reading manifest '%s'", toml_path);
        fclose(f);
        return 1;
    }
    if (fread(text, 1, (size_t)n, f) != (size_t)n) {
        pkg_error_set(error, PKG_ERROR_IO, 0, "cannot read manifest '%s': %s",
                      toml_path, strerror(errno));
        fclose(f);
        free(text);
        return 1;
    }
    text[n] = '\n';
    text[n + 1] = '\0';
    fclose(f);

    char *nul = memchr(text, '\0', (size_t)n);
    if (nul) {
        size_t bad_line = 1;
        for (char *s = text; s < nul; s++)
            if (*s == '\n')
                bad_line++;
        pkg_error_set(error, PKG_ERROR_SYNTAX, bad_line,
                      "manifest contains an embedded NUL byte");
        free(text);
        return 1;
    }

    zov_path_dirname(toml_path, p->dir, sizeof(p->dir));

    PkgSection sec = SEC_NONE;
    PkgDep cur_dep;
    int have_cur_dep = 0;
    unsigned int seen_package_fields = 0;
    unsigned int seen_clib_fields = 0;
    unsigned int seen_sections = 0;
    size_t line_number = 0;
    char *line = text;
    while (*line) {
        char *nl = strchr(line, '\n');
        char *end = nl;
        line_number++;
        end = find_comment(line, end);
        char *s = line;
        line = nl ? nl + 1 : line + strlen(line);
        end = trim(&s, end);
        if (!*s)
            continue;
        if (*s == '[') {
            if (s + 1 < end && s[1] == '[') {
                pkg_error_set(error, PKG_ERROR_SYNTAX, line_number,
                              "array tables are not supported in package manifests");
                goto parse_error;
            }
            if (have_cur_dep) {
                da_push(&p->deps, cur_dep);
                have_cur_dep = 0;
            }
            char *cb = memchr(s + 1, ']', (size_t)(end - (s + 1)));
            if (!cb) {
                pkg_error_set(error, PKG_ERROR_SYNTAX, line_number,
                              "unterminated section header");
                goto parse_error;
            }
            if (!only_space(cb + 1, end)) {
                pkg_error_set(error, PKG_ERROR_SYNTAX, line_number,
                              "unexpected content after section header");
                goto parse_error;
            }
            *cb = '\0';
            char name[128];
            if (strlen(s + 1) >= sizeof(name)) {
                pkg_error_set(error, PKG_ERROR_SYNTAX, line_number,
                              "manifest section name is too long");
                goto parse_error;
            }
            memcpy(name, s + 1, strlen(s + 1) + 1);
            char *ns = name;
            size_t nl2 = strlen(ns);
            while (nl2 && (ns[nl2 - 1] == ' ' || ns[nl2 - 1] == '\t'))
                ns[--nl2] = '\0';
            unsigned int section_bit = 0;
            if (strcmp(ns, "package") == 0)
                section_bit = 1u << 0;
            else if (strcmp(ns, "c-libraries") == 0)
                section_bit = 1u << 2;
            /* The legacy `zov pkg add` appends one dependencies table per
             * dependency. Accept those repeated tables during migration;
             * duplicate dependency keys are still rejected below. */
            if (section_bit && (seen_sections & section_bit)) {
                pkg_error_set(error, PKG_ERROR_DUPLICATE, line_number,
                              "duplicate manifest section '[%s]'", ns);
                goto parse_error;
            }
            seen_sections |= section_bit;
            section_from_name(ns, &sec);
            if (sec == SEC_NONE) {
                pkg_error_set(error, PKG_ERROR_SYNTAX, line_number,
                              "unsupported manifest section '[%s]'", ns);
                goto parse_error;
            }
            continue;
        }
        char *eq = strchr(s, '=');
        if (!eq) {
            pkg_error_set(error, PKG_ERROR_SYNTAX, line_number,
                          "expected key = value");
            goto parse_error;
        }
        *eq = '\0';
        char *ks = s;
        char *ke = eq;
        trim(&ks, ke);
        char *v = eq + 1;
        if (sec == SEC_PACKAGE) {
            unsigned int field_bit = 0;
            if (strcmp(ks, "freestanding") == 0)
                field_bit = 1u << 0;
            else if (strcmp(ks, "name") == 0)
                field_bit = 1u << 1;
            else if (strcmp(ks, "version") == 0)
                field_bit = 1u << 2;
            else if (strcmp(ks, "edition") == 0)
                field_bit = 1u << 3;
            else if (strcmp(ks, "zovc") == 0)
                field_bit = 1u << 4;
            else if (strcmp(ks, "entry") == 0)
                field_bit = 1u << 5;
            if (field_bit && (seen_package_fields & field_bit)) {
                pkg_error_set(error, PKG_ERROR_DUPLICATE, line_number,
                              "duplicate package field '%s'", ks);
                goto parse_error;
            }
            seen_package_fields |= field_bit;
            char tmp[512];
            if (strcmp(ks, "freestanding") == 0) {
                /* bare boolean: true/false (quoted spelling also fine) */
                if (!parse_quoted(&v, end, tmp, sizeof(tmp))) {
                    char *vs = v;
                    trim(&vs, end);
                    if (!copy_checked(tmp, sizeof(tmp), vs)) {
                        pkg_error_set(error, PKG_ERROR_VALUE, line_number,
                                      "package.freestanding value is too long");
                        goto parse_error;
                    }
                } else if (!only_space(v, end)) {
                    pkg_error_set(error, PKG_ERROR_SYNTAX, line_number,
                                  "package.freestanding has trailing content");
                    goto parse_error;
                }
                if (strcmp(tmp, "true") != 0 && strcmp(tmp, "false") != 0
                    && strcmp(tmp, "1") != 0 && strcmp(tmp, "0") != 0) {
                    pkg_error_set(error, PKG_ERROR_VALUE, line_number,
                                  "package.freestanding must be a boolean");
                    goto parse_error;
                }
                p->freestanding = (strcmp(tmp, "true") == 0
                                   || strcmp(tmp, "1") == 0);
            } else {
                if (!parse_quoted(&v, end, tmp, sizeof(tmp))) {
                    pkg_error_set(error, PKG_ERROR_VALUE, line_number,
                                  "package.%s must be a string", ks);
                    goto parse_error;
                }
                if (!only_space(v, end)) {
                    pkg_error_set(error, PKG_ERROR_SYNTAX, line_number,
                                  "package.%s has trailing content", ks);
                    goto parse_error;
                }
                char *dst = NULL;
                size_t cap = 0;
                if (strcmp(ks, "name") == 0) {
                    dst = p->name;
                    cap = sizeof(p->name);
                } else if (strcmp(ks, "version") == 0) {
                    dst = p->version;
                    cap = sizeof(p->version);
                } else if (strcmp(ks, "edition") == 0) {
                    dst = p->edition;
                    cap = sizeof(p->edition);
                } else if (strcmp(ks, "zovc") == 0) {
                    dst = p->min_zovc;
                    cap = sizeof(p->min_zovc);
                } else if (strcmp(ks, "entry") == 0) {
                    dst = p->entry;
                    cap = sizeof(p->entry);
                }
                if (dst && !copy_checked(dst, cap, tmp)) {
                    pkg_error_set(error, PKG_ERROR_VALUE, line_number,
                                  "package.%s exceeds the %zu-byte limit",
                                  ks, cap - 1);
                    goto parse_error;
                }
                if (strcmp(ks, "name") == 0 && tmp[0]
                    && !safe_identifier_segment(tmp)) {
                    pkg_error_set(error, PKG_ERROR_VALUE, line_number,
                                  "package.name must be a safe path component");
                    goto parse_error;
                }
            }
        } else if (sec == SEC_DEPS) {
            if (have_cur_dep) {
                da_push(&p->deps, cur_dep);
                have_cur_dep = 0;
            }
            memset(&cur_dep, 0, sizeof(cur_dep));
            if (!copy_checked(cur_dep.name, sizeof(cur_dep.name), ks)) {
                pkg_error_set(error, PKG_ERROR_VALUE, line_number,
                              "dependency name exceeds the %zu-byte limit",
                              sizeof(cur_dep.name) - 1);
                goto parse_error;
            }
            if (!safe_identifier_segment(cur_dep.name)) {
                pkg_error_set(error, PKG_ERROR_VALUE, line_number,
                              "dependency name must be a safe path component");
                goto parse_error;
            }
            char *v0 = v;
            trim(&v0, end);
            v = v0;
            if (*v == '{') {
                if (!parse_dep_table(v + 1, end, &cur_dep, error,
                                     line_number)) {
                    goto parse_error;
                }
            } else {
                char tmp[512];
                if (parse_quoted(&v, end, tmp, sizeof(tmp))) {
                    if (!only_space(v, end)) {
                        pkg_error_set(error, PKG_ERROR_SYNTAX, line_number,
                                      "dependency '%s' has trailing content",
                                      cur_dep.name);
                        goto parse_error;
                    }
                    if (!copy_checked(cur_dep.path, sizeof(cur_dep.path), tmp)) {
                        pkg_error_set(error, PKG_ERROR_VALUE, line_number,
                                      "dependency '%s' path exceeds the %zu-byte limit",
                                      cur_dep.name, sizeof(cur_dep.path) - 1);
                        goto parse_error;
                    }
                    cur_dep.source_type = PKG_DEP_SOURCE_PATH;
                } else {
                    pkg_error_set(error, PKG_ERROR_VALUE, line_number,
                                  "dependency '%s' must be a path string or inline table",
                                  cur_dep.name);
                    goto parse_error;
                }
            }
            if (pkg_find_dep(p, cur_dep.name) != NULL
                || (have_cur_dep
                    && strcmp(cur_dep.name, ks) == 0)) {
                pkg_error_set(error, PKG_ERROR_DUPLICATE, line_number,
                              "duplicate dependency '%s'", cur_dep.name);
                goto parse_error;
            }
            have_cur_dep = 1;
        } else if (sec == SEC_CLIBS) {
            unsigned int field_bit = 0;
            if (strcmp(ks, "links") == 0)
                field_bit = 1u << 0;
            else if (strcmp(ks, "include_dirs") == 0)
                field_bit = 1u << 1;
            if (field_bit && (seen_clib_fields & field_bit)) {
                pkg_error_set(error, PKG_ERROR_DUPLICATE, line_number,
                              "duplicate c-libraries field '%s'", ks);
                goto parse_error;
            }
            seen_clib_fields |= field_bit;
            if (strcmp(ks, "links") == 0) {
                if (!parse_str_array(&v, end, (StrPtrList *)&p->links)) {
                    pkg_error_set(error, PKG_ERROR_VALUE, line_number,
                                  "c-libraries.links must be a string array");
                    goto parse_error;
                }
            } else if (strcmp(ks, "include_dirs") == 0) {
                if (!parse_str_array(&v, end, (StrPtrList *)&p->include_dirs)) {
                    pkg_error_set(error, PKG_ERROR_VALUE, line_number,
                                  "c-libraries.include_dirs must be a string array");
                    goto parse_error;
                }
            }
        }
    }
    if (have_cur_dep)
        da_push(&p->deps, cur_dep);
    free(text);
    if (!p->name[0])
        snprintf(p->name, sizeof(p->name), "app");
    if (!p->entry[0])
        snprintf(p->entry, sizeof(p->entry), "src/main.zov");
    return 0;

parse_error:
    free(text);
    pkg_free(p);
    return 1;
}

PkgDep *pkg_find_dep(Pkg *p, const char *name)
{
    for (size_t i = 0; i < p->deps.len; i++)
        if (strcmp(p->deps.items[i].name, name) == 0)
            return &p->deps.items[i];
    return NULL;
}

void pkg_free(Pkg *p)
{
    for (size_t i = 0; i < p->links.len; i++)
        free(p->links.items[i]);
    for (size_t i = 0; i < p->include_dirs.len; i++)
        free(p->include_dirs.items[i]);
    free(p->links.items);
    free(p->include_dirs.items);
    free(p->deps.items);
    memset(p, 0, sizeof(*p));
}
