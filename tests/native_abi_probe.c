/* SPDX-License-Identifier: GPL-3.0-only */
#include <stdint.h>
#include <stdio.h>

#ifdef ZOV_C99_REFERENCE
#define add_pair zov_add_pair
#define subtract_pair zov_subtract_pair
#define multiply_pair zov_multiply_pair
#define reassigned zov_reassigned
#define local_chain zov_local_chain
#define sum_six zov_sum_six
#define classify zov_classify
#define equal_code zov_equal_code
#define absolute zov_absolute
#endif

extern int32_t add_pair(int32_t, int32_t);
extern int32_t subtract_pair(int32_t, int32_t);
extern int32_t multiply_pair(int32_t, int32_t);
extern int32_t reassigned(int32_t, int32_t);
extern int32_t local_chain(int32_t, int32_t);
extern int32_t sum_six(int32_t, int32_t, int32_t, int32_t, int32_t, int32_t);
extern int32_t classify(int32_t, int32_t);
extern int32_t equal_code(int32_t, int32_t);
extern int32_t absolute(int32_t);

int main(void)
{
    printf("add %d %d %d\n", add_pair(-13, 5),
           add_pair(INT32_MAX - 1, 1), add_pair(INT32_MIN, 0));
    printf("sub %d %d %d\n", subtract_pair(5, 13),
           subtract_pair(INT32_MAX, 1), subtract_pair(INT32_MIN + 1, 1));
    printf("mul %d %d %d\n", multiply_pair(-13, 5),
           multiply_pair(-32768, 2), multiply_pair(0, INT32_MAX));
    printf("reassigned %d %d\n", reassigned(13, 5), reassigned(-7, 2));
    printf("locals %d %d\n", local_chain(13, 5), local_chain(-7, 2));
    printf("sum6 %d %d\n", sum_six(-13, 5, 1, 2, 3, 4),
           sum_six(1, 2, 3, 4, 5, 6));
    printf("classify %d %d %d %d\n", classify(-13, 0), classify(0, 0),
           classify(7, 2), classify(INT32_MAX - 1, INT32_MAX));
    printf("equal %d %d\n", equal_code(0, 0), equal_code(-1, 1));
    printf("abs %d %d %d\n", absolute(-13), absolute(0), absolute(13));
    return 0;
}
