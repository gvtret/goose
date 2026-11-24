#include <stddef.h>

/* Helpers the compiler may call in a freestanding build. gcc emits
 * __popcountdi2/__popcountsi2 for __builtin_popcount at -O0. */

int __popcountdi2(long long value) {
    unsigned long long x = (unsigned long long)value;
    int count = 0;
    while (x) {
        count += (int)(x & 1u);
        x >>= 1;
    }
    return count;
}

int __popcountsi2(int value) {
    unsigned int x = (unsigned int)value;
    int count = 0;
    while (x) {
        count += (int)(x & 1u);
        x >>= 1;
    }
    return count;
}
