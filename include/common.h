/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 entropiee and contributors
 */

#ifndef ZOV_COMMON_H
#define ZOV_COMMON_H

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct Span {
    const char *file;
    size_t line;
    size_t col;
    const char *start; /* token text bounds; widened by composite exprs */
    const char *end;
} Span;

typedef struct Arena {
    char *base; /* current block */
    size_t cap;
    size_t off;
    /* chained blocks: growth must never move prior allocations */
    char **blocks;
    size_t nblocks;
    size_t blockscap;
} Arena;

void arena_init(Arena *a, size_t cap);
void arena_destroy(Arena *a);
void *arena_alloc(Arena *a, size_t size, size_t align);
char *arena_strndup(Arena *a, const char *s, size_t n);

const char *str_intern(const char *start, const char *end);
const char *str_intern_c(const char *s);
int zstr_eq(const char *a, const char *b);

#if defined(__GNUC__)
#define ZOV_NORETURN __attribute__((noreturn))
#else
#define ZOV_NORETURN
#endif

/* Compiler bug or resource exhaustion: reported as an internal error. */
void ZOV_NORETURN fatal(const char *fmt, ...);
/* Environment failure (I/O, missing toolchain): reported as a plain error. */
void ZOV_NORETURN failure(const char *fmt, ...);
/* User-facing diagnostic at a source span; code must exist in diag.c. */
void ZOV_NORETURN fatal_at(const char *code, Span span, const char *fmt, ...);

/* Typed dynamic array; POD storage, geometric growth. */
#define DA(T) struct { T *items; size_t len; size_t cap; }

#define da_push(da, item)                                                       \
    do {                                                                        \
        if ((da)->len >= (da)->cap) {                                           \
            size_t da_cap_ = (da)->cap ? (da)->cap * 2 : 8;                     \
            void *da_p_ = realloc((da)->items,                                  \
                                   da_cap_ * sizeof(*(da)->items));             \
            if (!da_p_)                                                         \
                fatal("out of memory");                                         \
            (da)->items = da_p_;                                                \
            (da)->cap = da_cap_;                                                \
        }                                                                       \
        (da)->items[(da)->len++] = (item);                                      \
    } while (0)

#endif /* ZOV_COMMON_H */
