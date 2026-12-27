#include <stdint.h>
int main(void) {
    int32_t sum = 0;
    for (int32_t i = 0; i < 2000000; ++i) {
        int32_t left = (i * 17 + 5) & 31;
        int32_t right = (i * 13 + 11) & 15;
        sum += left * right;
    }
    return sum == INT32_C(231000000) ? 0 : 1;
}
