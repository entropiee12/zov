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

static void copy_clamped(char *dst, size_t cap, const char *src)
{
    size_t n = strlen(src);
    if (n >= cap)
        n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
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

static void trim(char **ps, char *end)
{
    char *s = *ps;
    while (s < end && (*s == ' ' || *s == '\t' || *s == '\r'))
        s++;
    while (end > s && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r'))
        end--;
    *end = '\0';
    *ps = s;
}

static int parse_quoted(char **pv, char *end, char *out, size_t outcap)
{
    char *s = *pv;
    trim(&s, end);
    if (s == end || *s != '"')
        return 0;
    s++;
    size_t n = 0;
    while (s < end && *s != '"') {
        if (n + 1 >= outcap)
            return 0;
        out[n++] = *s++;
    }
    if (s == end)
        return 0;
    out[n] = '\0';
    *pv = s + 1;
    return 1;
}

typedef DA(char *) StrPtrList;

/* ["a", "b"] -> malloc'd string list */
static int parse_str_array(char **pv, char *end, StrPtrList *out)
{
    char *s = *pv;
    trim(&s, end);
    if (s == end || *s != '[')
        return 0;
    s++;
    for (;;) {
        char tmp[512];
        while (s < end && (*s == ' ' || *s == '\t' || *s == ','))
            s++;
        if (s < end && *s == ']')
            return 1;
        if (!parse_quoted(&s, end, tmp, sizeof(tmp)))
            return 0;
        da_push(out, dup_str(tmp));
    }
}

/* { path = "..", git = "..." } -> dep fields */
static int parse_dep_table(char *s, char *end, PkgDep *dep)
{
    while (s < end) {
        while (s < end && (*s == ' ' || *s == '\t' || *s == ','))
            s++;
        if (s < end && *s == '}')
            return 1;
        if (s >= end)
            return 0;
        char *keq = memchr(s, '=', (size_t)(end - s));
        if (!keq)
            return 0;
        char *ks = s;
        char *ke = keq;
        trim(&ks, ke);
        *ke = '\0';
        char tmp[512];
        char *v = keq + 1;
        if (!parse_quoted(&v, end, tmp, sizeof(tmp)))
            return 0;
        if (strcmp(ks, "path") == 0) {
            dep->source_type = PKG_DEP_SOURCE_PATH;
            copy_clamped(dep->path, sizeof(dep->path), tmp);
        }
        if (strcmp(ks, "git") == 0) {
            dep->source_type = PKG_DEP_SOURCE_GIT;
            copy_clamped(dep->git, sizeof(dep->git), tmp);
        }
        if (strcmp(ks, "rev") == 0 || strcmp(ks, "tag") == 0)
            copy_clamped(dep->rev, sizeof(dep->rev), tmp);
        if (strcmp(ks, "url") == 0) {
            dep->source_type = PKG_DEP_SOURCE_URL;
            copy_clamped(dep->url, sizeof(dep->url), tmp);
        }
        if (strcmp(ks, "sha256") == 0)
            copy_clamped(dep->sha256, sizeof(dep->sha256), tmp);
        s = v;
    }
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

    zov_path_dirname(toml_path, p->dir, sizeof(p->dir));

    PkgSection sec = SEC_NONE;
    PkgDep cur_dep;
    int have_cur_dep = 0;
    size_t line_number = 0;
    char *line = text;
    while (*line) {
        char *nl = strchr(line, '\n');
        char *end = nl;
        line_number++;
        char *hash = memchr(line, '#', (size_t)(end - line));
        if (hash && hash != line)
            end = hash; /* trailing comments only */
        char *s = line;
        line = nl ? nl + 1 : line + strlen(line);
        trim(&s, end);
        if (!*s)
            continue;
        if (*s == '[') {
            if (have_cur_dep) {
                da_push(&p->deps, cur_dep);
                have_cur_dep = 0;
            }
            char *cb = strchr(s, ']');
            if (!cb) {
                pkg_error_set(error, PKG_ERROR_SYNTAX, line_number,
                              "unterminated section header");
                goto parse_error;
            }
            *cb = '\0';
            char name[128];
            snprintf(name, sizeof(name), "%s", s + 1);
            char *ns = name;
            size_t nl2 = strlen(ns);
            while (nl2 && (ns[nl2 - 1] == ' ' || ns[nl2 - 1] == '\t'))
                ns[--nl2] = '\0';
            section_from_name(ns, &sec);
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
            char tmp[512];
            if (strcmp(ks, "freestanding") == 0) {
                /* bare boolean: true/false (quoted spelling also fine) */
                if (!parse_quoted(&v, end, tmp, sizeof(tmp))) {
                    char *vs = v;
                    trim(&vs, end);
                    copy_clamped(tmp, sizeof(tmp), vs);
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
                if (strcmp(ks, "name") == 0)
                    copy_clamped(p->name, sizeof(p->name), tmp);
                if (strcmp(ks, "version") == 0)
                    copy_clamped(p->version, sizeof(p->version), tmp);
                if (strcmp(ks, "edition") == 0)
                    copy_clamped(p->edition, sizeof(p->edition), tmp);
                if (strcmp(ks, "zovc") == 0)
                    copy_clamped(p->min_zovc, sizeof(p->min_zovc), tmp);
                if (strcmp(ks, "entry") == 0)
                    copy_clamped(p->entry, sizeof(p->entry), tmp);
            }
        } else if (sec == SEC_DEPS) {
            if (have_cur_dep) {
                da_push(&p->deps, cur_dep);
                have_cur_dep = 0;
            }
            memset(&cur_dep, 0, sizeof(cur_dep));
            copy_clamped(cur_dep.name, sizeof(cur_dep.name), ks);
            char *v0 = v;
            trim(&v0, end);
            v = v0;
            if (*v == '{') {
                if (!parse_dep_table(v + 1, end, &cur_dep)) {
                    pkg_error_set(error, PKG_ERROR_SYNTAX, line_number,
                                  "dependency '%s' has a malformed inline table",
                                  cur_dep.name);
                    goto parse_error;
                }
            } else {
                char tmp[512];
                if (parse_quoted(&v, end, tmp, sizeof(tmp))) {
                    copy_clamped(cur_dep.path, sizeof(cur_dep.path), tmp);
                    cur_dep.source_type = PKG_DEP_SOURCE_PATH;
                } else {
                    pkg_error_set(error, PKG_ERROR_VALUE, line_number,
                                  "dependency '%s' must be a path string or inline table",
                                  cur_dep.name);
                    goto parse_error;
                }
            }
            have_cur_dep = 1;
        } else if (sec == SEC_CLIBS) {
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
