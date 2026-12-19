/* SPDX-License-Identifier: GPL-3.0-only */
/* Host-only microbenchmark. Each process runs exactly one strategy. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef USE_VM
#include <sys/mman.h>
#include <unistd.h>
#endif

enum { COUNT = 100003, CHUNK = 1024, RESERVE = 64 * 1024 * 1024 };
typedef enum { VECTOR, BUMP, SEGMENTS, STACK } Strategy;

static void require(int ok)
{
    if (!ok) {
        fputs("storage benchmark failed\n", stderr);
        exit(1);
    }
}

int main(int argc, char **argv)
{
    const char *names[] = {"vector", "bump", "segments", "stack"};
    int mode = 0;
    require(argc == 2);
    while (mode < 4 && strcmp(argv[1], names[mode]))
        ++mode;
    require(mode < 4);
#ifndef USE_VM
    require(mode != STACK);
#endif
    uint32_t *data = NULL, **chunks = NULL;
    size_t calls = 0, bytes = 0, capacity = 0, pages = 0;
    const size_t count = (COUNT + CHUNK - 1) / CHUNK;
    clock_t start = clock();
    if (mode == BUMP) {
        bytes = COUNT * sizeof(*data);
        data = malloc(bytes);
        require(data != NULL);
        ++calls;
    } else if (mode == SEGMENTS) {
        bytes = count * sizeof(*chunks);
        chunks = malloc(bytes);
        require(chunks != NULL);
        ++calls;
    }
#ifdef USE_VM
    else if (mode == STACK) {
        long page = sysconf(_SC_PAGESIZE);
        require(page > 0 && RESERVE % page == 0);
        pages = (size_t)page;
        data = mmap(NULL, RESERVE, PROT_NONE, MAP_PRIVATE | MAP_ANON, -1, 0);
        require(data != MAP_FAILED);
        ++calls;
    }
#endif
    uint32_t *first = NULL;
    for (size_t i = 0; i < COUNT; ++i) {
        if (mode == VECTOR && i == capacity) {
            capacity = 2 * capacity + 1;
            bytes = capacity * sizeof(*data);
            uint32_t *next = realloc(data, bytes);
            require(next != NULL);
            data = next;
            ++calls;
        } else if (mode == SEGMENTS && i % CHUNK == 0) {
            chunks[i / CHUNK] = malloc(CHUNK * sizeof(*data));
            require(chunks[i / CHUNK] != NULL);
            bytes += CHUNK * sizeof(*data);
            ++calls;
        }
#ifdef USE_VM
        else if (mode == STACK && i * sizeof(*data) >= bytes) {
            require(bytes <= RESERVE - pages);
            require(mprotect((char *)data + bytes, pages, PROT_READ | PROT_WRITE) == 0);
            bytes += pages;
            ++calls;
        }
#endif
        uint32_t *slot = chunks ? &chunks[i / CHUNK][i % CHUNK] : &data[i];
        *slot = (uint32_t)i + 1;
        if (i == 0 && mode != VECTOR)
            first = slot;
    }
    if (first)
        require(first == (chunks ? chunks[0] : data) && *first == 1);
    uint64_t sum = 0;
    for (size_t i = 0; i < COUNT; ++i)
        sum += chunks ? chunks[i / CHUNK][i % CHUNK] : data[i];
    require(sum == (uint64_t)COUNT * (COUNT + 1) / 2);
    if (chunks) {
        for (size_t i = 0; i < count; ++i)
            free(chunks[i]);
        free(chunks);
    }
#ifdef USE_VM
    else if (mode == STACK) {
        require(munmap(data, RESERVE) == 0);
    }
#endif
    else {
        free(data);
    }
    clock_t stop = clock();
    require(start != (clock_t)-1 && stop >= start);
    printf("%s,%lu,%lu,%lu,%.1f\n", names[mode], (unsigned long)calls,
           (unsigned long)bytes, (unsigned long)pages,
           1000000.0 * (stop - start) / CLOCKS_PER_SEC);
    return 0;
}
