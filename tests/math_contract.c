/* SPDX-License-Identifier: GPL-3.0-only */
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE 1
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>

/* Exercise each CRT width independently of the runner's implementation. */
#undef RAND_MAX
#define RAND_MAX TEST_RAND_MAX
static int digit;
static unsigned draws;
static int sample_digit(void)
{
    if (++draws > 4) {
        fputs("unexpected number of random draws\n", stderr);
        exit(1);
    }
    if (digit < 0)
        return draws == 1 ? RAND_MAX : 1;
    return digit;
}

#define rand sample_digit

#define main zov_generated_main
#include "math_generated.h"
#undef main
#undef rand

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "math contract failed at line %d: %s\n", __LINE__, #expr); \
    return 1; } } while (0)

int main(void)
{
    double half_up = nextafter(0.5, INFINITY);
    double half_down = nextafter(0.5, -INFINITY);
    double neg_half_up = nextafter(-0.5, INFINITY);
    double neg_half_down = nextafter(-0.5, -INFINITY);
    double inf = INFINITY, nan = NAN;
    double big = 4503599627370496.0;

    /* A host round() can disagree at a half-neighbor. Check the exact
       ties-away result, including the sign of zero, on every platform. */
    const struct { double input, rounded; } cases[] = {
        { -INFINITY, -INFINITY }, { -big - 1, -big - 1 }, { -big, -big },
        { -big + 0.5, -big }, { -2.5, -3.0 }, { -1.5, -2.0 }, { -1.0, -1.0 },
        { neg_half_down, -1.0 }, { -0.5, -1.0 }, { neg_half_up, -0.0 },
        { -0.25, -0.0 }, { -0.0, -0.0 }, { 0.0, 0.0 }, { 0.25, 0.0 },
        { half_down, 0.0 }, { 0.5, 1.0 }, { half_up, 1.0 },
        { 1.0, 1.0 }, { 1.5, 2.0 }, { 2.5, 3.0 }, { big - 0.5, big },
        { big, big }, { big + 1, big + 1 }, { INFINITY, INFINITY }
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        double x = cases[i].input;
        double expected = cases[i].rounded;
        double host = round(x);
        double a = zov_zovmod_math__floor(x);
        double b = zov_zovmod_math__ceil(x);
        double c = zov_zovmod_math__round(x);
        CHECK(a == floor(x) && !!signbit(a) == !!signbit(floor(x)));
        CHECK(b == ceil(x) && !!signbit(b) == !!signbit(ceil(x)));
        if (c != expected || !!signbit(c) != !!signbit(expected)) {
            fprintf(stderr, "round contract failed for %.17g: got %.17g, expected %.17g\n",
                    x, c, expected);
            return 1;
        }
        if (host != expected || !!signbit(host) != !!signbit(expected))
            printf("Host round(%.17g) returned %.17g, Zov returned %.17g\n", x, host, c);
        CHECK(zov_zovmod_math__fabs(x) == fabs(x));
    }
    CHECK(zov_zovmod_math__sqrt(inf) == inf);
    CHECK(isnan(zov_zovmod_math__sqrt(nan)));
    CHECK(zov_zovmod_math__sqrt(-1.0) == 0.0);
    CHECK(zov_zovmod_math__sqrt(0.25) == 0.5);
    CHECK(zov_zovmod_math__fmin(3.25, -2.5) == fmin(3.25, -2.5));
    CHECK(zov_zovmod_math__fmax(3.25, -2.5) == fmax(3.25, -2.5));
    CHECK(signbit(zov_zovmod_math__fmin(0.0, -0.0)));
    CHECK(!signbit(zov_zovmod_math__fmax(0.0, -0.0)));
    CHECK(signbit(zov_zovmod_math__fmin(-0.0, 0.0)));
    CHECK(!signbit(zov_zovmod_math__fmax(-0.0, 0.0)));
    CHECK(signbit(zov_zovmod_math__fmax(-0.0, -0.0)));
    CHECK(!signbit(zov_zovmod_math__fmin(0.0, 0.0)));
    CHECK(zov_zovmod_math__fmin(nan, 4.0) == 4.0);
    CHECK(zov_zovmod_math__fmax(4.0, nan) == 4.0);
    CHECK(isnan(zov_zovmod_math__fmin(nan, nan)));
    CHECK(zov_zovmod_math__fclamp(12.5, -3.0, 8.0) == 8.0);
    CHECK(zov_zovmod_math__fclamp(-4.0, -3.0, 8.0) == -3.0);
    CHECK(zov_zovmod_math__fclamp(1.25, -3.0, 8.0) == 1.25);
    CHECK(zov_zovmod_math__fabs(-3.25) == fabs(-3.25));
    CHECK(!signbit(zov_zovmod_math__fabs(-0.0)));
    CHECK(isnan(zov_zovmod_math__fabs(nan)));
    CHECK(isnan(zov_zovmod_math__floor(nan)));
    CHECK(isnan(zov_zovmod_math__ceil(nan)));
    CHECK(isnan(zov_zovmod_math__round(nan)));

    digit = 0;
    CHECK(zov_zovmod_math__randint(INT32_MIN, INT32_MAX) == INT32_MIN);
    CHECK(draws == (RAND_MAX == 32767 ? 3u : 2u));
    draws = 0;
    digit = RAND_MAX;
    CHECK(zov_zovmod_math__randint(INT32_MIN, INT32_MAX) == INT32_MAX);
    draws = 0;
    digit = -1; /* Reject the incomplete bucket, then draw 1. */
    CHECK(zov_zovmod_math__randint(-3, -1) == -2 && draws == 2);
    return 0;
}
