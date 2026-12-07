/* SPDX-License-Identifier: GPL-3.0-only */
#include <stddef.h>
#include <stdlib.h>

static int fail_realloc;
static unsigned free_calls;

static void *test_realloc(void *ptr, size_t size)
{
    if (fail_realloc) {
        return NULL;
    }
    return realloc(ptr, size);
}

static void test_free(void *ptr)
{
    free_calls++;
    free(ptr);
}

#define ZOV_ALLOC_REALLOC test_realloc
#define ZOV_ALLOC_FREE test_free
#include <zov_alloc.h>

int main(void)
{
    int *ptr = (int *)zov_rt_alloc(sizeof(*ptr));
    int *grown;

    if (!ptr) {
        return 1;
    }
    ptr[0] = 73;
    fail_realloc = 1;
    grown = (int *)zov_rt_realloc(ptr, sizeof(*ptr) * 2u);
    if (grown || ptr[0] != 73) {
        return 2;
    }
    fail_realloc = 0;
    zov_rt_free(ptr);
    if (free_calls != 1u) {
        return 3;
    }
    zov_rt_free(NULL);
    if (free_calls != 2u) {
        return 4;
    }
    return 0;
}
