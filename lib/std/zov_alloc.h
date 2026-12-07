/*
 * Copyright (c) 2026 entropiee and contributors
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 *
 * 1. Redistributions of source code must retain the above copyright notice,
 *    this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
 * LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 * POSSIBILITY OF SUCH DAMAGE.
 */

#ifndef ZOV_ALLOC_H
#define ZOV_ALLOC_H

#include <stddef.h>

/*
 * Private allocation boundary shared by std::mem and generated String code.
 * Requests are nonzero and callers check size arithmetic before entry.
 * Successful results have malloc alignment. Reallocation follows C realloc
 * ownership rules: failure returns null and leaves the old block live;
 * success transfers the old block into the returned allocation. Free accepts
 * null. std::mem routes a null result through the standard assertion panic;
 * generated String code uses its OOM panic.
 *
 * Hosted tests may override these two hooks to exercise failure behavior.
 */

#ifdef __cplusplus
extern "C" {
#endif

#ifdef ZOV_FREESTANDING
/* The platform supplies malloc/realloc/free-compatible hooks. */
void *zov_rt_realloc(void *ptr, size_t size);
void zov_rt_free(void *ptr);
#else
#include <stdlib.h>

#ifndef ZOV_ALLOC_REALLOC
#define ZOV_ALLOC_REALLOC realloc
#endif
#ifndef ZOV_ALLOC_FREE
#define ZOV_ALLOC_FREE free
#endif

static inline void *zov_rt_realloc(void *ptr, size_t size)
{
    return ZOV_ALLOC_REALLOC(ptr, size);
}

static inline void zov_rt_free(void *ptr)
{
    ZOV_ALLOC_FREE(ptr);
}
#endif

static inline void *zov_rt_alloc(size_t size)
{
    return zov_rt_realloc(NULL, size);
}

#ifdef __cplusplus
}
#endif

#endif /* ZOV_ALLOC_H */
