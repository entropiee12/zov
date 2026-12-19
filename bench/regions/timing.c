/* SPDX-License-Identifier: GPL-3.0-only */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

extern int check_plan(void);
extern int32_t zov_probe(int32_t, int32_t);
extern int32_t region_probe(int32_t, int32_t);

int main(int argc, char **argv)
{
    if (argc == 1)
        return check_plan();
    if (argc != 2 || (strcmp(argv[1], "local") && strcmp(argv[1], "region")))
        return 1;
    int32_t (*probe)(int32_t, int32_t) =
        strcmp(argv[1], "local") == 0 ? zov_probe : region_probe;
    clock_t start = clock();
    for (int32_t i = 0; i < 1000000; ++i)
        if (probe(i, -i) != i)
            return 2;
    clock_t end = clock();
    if (start == (clock_t)-1 || end < start)
        return 3;
    printf("%.1f\n", 1000000.0 * (end - start) / CLOCKS_PER_SEC);
    return 0;
}
