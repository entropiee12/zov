/* SPDX-License-Identifier: GPL-3.0-only */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>

static unsigned realloc_calls;
static unsigned free_calls;
static void *live;

void *zov_rt_realloc(void *ptr, size_t size)
{
    void *result;
    realloc_calls++;
    if (ptr != live || size == 0u) {
        abort();
    }
    if (realloc_calls == 1u || realloc_calls == 3u || realloc_calls == 4u) {
        return NULL;
    }
    result = realloc(ptr, size);
    if (!result) {
        abort();
    }
    live = result;
    return result;
}

void zov_rt_free(void *ptr)
{
    if (!ptr || ptr != live) {
        abort();
    }
    free_calls++;
    free(ptr);
    live = NULL;
}

extern int zov_generated_main(int argc, char **argv);

int main(void)
{
    int status = zov_generated_main(0, NULL);
    if (status != 0 || realloc_calls != 6u || free_calls != 3u || live) {
        fprintf(stderr, "region failure: status=%d realloc=%u free=%u\n",
                status, realloc_calls, free_calls);
        return 1;
    }
    return 0;
}
