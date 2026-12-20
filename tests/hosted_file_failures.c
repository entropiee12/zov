/* SPDX-License-Identifier: GPL-3.0-only */
/* Inject host errors into the actual generated Zov code. No special file,
 * permissions, or platform-specific failing device is needed. */
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE 1
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <zov_compat.h>

enum fault { OPEN, SEEK_END_FAIL, TELL, REWIND_FAIL, READ, WRITE, FLUSH, CLOSE };
static enum fault fault;
static unsigned allocations, releases, closes, reads;
static uint64_t slept;

static void *tracked_realloc(void *old, size_t size)
{
    int fresh = old == NULL;
    void *p = realloc(old, size);
    if (fresh && p)
        ++allocations;
    return p;
}

static void tracked_free(void *p)
{
    if (p)
        ++releases;
    free(p);
}

static FILE *test_open(const char *path, const char *mode)
{
    return fault == OPEN ? NULL : fopen(path, mode);
}

static int test_seek(FILE *fp, long offset, int origin)
{
    if ((fault == SEEK_END_FAIL && origin == SEEK_END) ||
        (fault == REWIND_FAIL && origin == SEEK_SET))
        return -1;
    return fseek(fp, offset, origin);
}

static long test_tell(FILE *fp)
{
    return fault == TELL ? -1L : ftell(fp);
}

static size_t test_read(void *p, size_t width, size_t count, FILE *fp)
{
    return fread(p, width, fault == READ && count ? count - 1 : count, fp);
}

static size_t test_write(const void *p, size_t width, size_t count, FILE *fp)
{
    return fwrite(p, width, fault == WRITE && count ? count - 1 : count, fp);
}

static int test_flush(FILE *fp)
{
    return fault == FLUSH ? EOF : fflush(fp);
}

static int test_close(FILE *fp)
{
    ++closes;
    int result = fclose(fp);
    return fault == CLOSE ? EOF : result;
}

static int test_stdin(int fd, void *p, size_t size)
{
    assert(fd == 0 && size == 1);
    if (reads++ != 0)
        return -1;
    *(unsigned char *)p = 'x';
    return 1;
}

static void test_sleep(unsigned int us)
{
    slept += us;
}

#define ZOV_ALLOC_REALLOC tracked_realloc
#define ZOV_ALLOC_FREE tracked_free
#define zov_fopen test_open
#define zov_read test_stdin
#define zov_usleep test_sleep
#define fseek test_seek
#define ftell test_tell
#define fread test_read
#define fwrite test_write
#define fflush test_flush
#define fclose test_close
#define main hosted_entry
#include "hosted_generated.h"
#undef main
#undef fclose
#undef fflush
#undef fwrite
#undef fread
#undef ftell
#undef fseek

/* Zov matches errors by name. Inspect the payload here as well, without
 * depending on the compiler's numbering of generated union types. */
#define EXPECT_FAILURE(operation, code) do {                  \
    closes = 0;                                               \
    assert((operation).tag == 1u);                            \
    assert(closes == (fault == OPEN ? 0u : 1u));              \
    assert(allocations == releases);                           \
    closes = 0;                                               \
    assert((operation).u.v1 == (code));                       \
    assert(closes == (fault == OPEN ? 0u : 1u));              \
    assert(allocations == releases);                           \
} while (0)

int main(void)
{
    const zov_str path = {(const uint8_t *)"test.bin", 8};
    const zov_str data = {(const uint8_t *)"abc", 3};
    FILE *seed = fopen("test.bin", "wb");
    assert(seed && fwrite("abc", 1, 3, seed) == 3);
    assert(fclose(seed) == 0);

    fault = OPEN;
    EXPECT_FAILURE(zov_zovmod_fs__readstr(path), 1);
    EXPECT_FAILURE(zov_zovmod_fs__writestr(path, data), 1);
    fault = SEEK_END_FAIL;
    EXPECT_FAILURE(zov_zovmod_fs__readstr(path), 2);
    fault = TELL;
    EXPECT_FAILURE(zov_zovmod_fs__readstr(path), 2);
    fault = REWIND_FAIL;
    EXPECT_FAILURE(zov_zovmod_fs__readstr(path), 2);
    fault = READ;
    EXPECT_FAILURE(zov_zovmod_fs__readstr(path), 3);
    fault = CLOSE;
    EXPECT_FAILURE(zov_zovmod_fs__readstr(path), 4);
    EXPECT_FAILURE(zov_zovmod_fs__writestr(path, data), 4);
    fault = WRITE;
    EXPECT_FAILURE(zov_zovmod_fs__writestr(path, data), 3);
    fault = FLUSH;
    EXPECT_FAILURE(zov_zovmod_fs__writestr(path, data), 3);

    assert(zov_zovmod_io__readline().tag == 2u && reads == 2);
    assert(zov_zovmod_io__readline().u.v2 == 1);
    assert(allocations != 0 && allocations == releases);

    /* Check conversion and chunk boundaries without sleeping for days. */
    zov_zovmod_time__sleepms(UINT32_MAX);
    assert(slept == (uint64_t)UINT32_MAX * 1000u);
    slept = 0;
    zov_zovmod_time__sleep(-1.0);
    zov_zovmod_time__sleep(0.0);
    zov_zovmod_time__sleep(1e30);
    assert(slept == 0);
    zov_zovmod_time__sleep(4295.25);
    assert(slept == UINT64_C(4295250000));
    return 0;
}
