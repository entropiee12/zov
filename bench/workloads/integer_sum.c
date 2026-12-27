#include <stdint.h>
int main(void) {
    int32_t sum = 0;
    for (int32_t i = 0; i < 2000000; ++i)
        sum += (i * 17 + 23) & 1023;
    return sum == INT32_C(1022996800) ? 0 : 1;
}
