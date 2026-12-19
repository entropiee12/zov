/* SPDX-License-Identifier: GPL-3.0-only */
#include <stdint.h>
#include <stdio.h>

enum { CAP = 8 };
typedef struct { size_t top; int32_t cells[CAP]; } Region;
extern int32_t zov_probe(int32_t, int32_t);

static int32_t selected(Region *r, int32_t a, int32_t b)
{
#include "plan.inc"
}

/* Single-threaded benchmark only. Keep the call boundary identical to
 * the separately compiled baseline, without adding an argument to its ABI. */
int32_t region_probe(int32_t a, int32_t b)
{
    static Region scratch;
    return selected(&scratch, a, b);
}

int check_plan(void)
{
    Region r = {0};
    for (size_t mark = 0; mark <= CAP; ++mark) {
        r.top = mark;
        for (size_t j = 0; j < CAP; ++j)
            r.cells[j] = -1;
        for (int i = -100; i <= 100; ++i) {
            if (selected(&r, i, 37) != zov_probe(i, 37) || r.top != mark)
                return 1;
            for (size_t j = 0; j < CAP; ++j) {
                if (j >= mark && j - mark < 4 && CAP - mark >= 4) {
                    if (r.cells[j] != ((j - mark) % 2 ? 37 : i))
                        return 2;
                } else if (r.cells[j] != -1) {
                    return 3;
                }
            }
        }
    }
    puts("PASS: 1809 differential calls including exact fit, rewind and fallback");
    return 0;
}
