#include <stdlib.h>

#include <stddef.h>

static void swap(char *a, char *b, size_t size) {
    for (size_t i = 0; i < size; i++) {
        char tmp = a[i];
        a[i] = b[i];
        b[i] = tmp;
    }
}

static void sort_range(char *base, size_t count, size_t size,
                       int (*compare)(const void *, const void *)) {
    if (count < 2) {
        return;
    }
    char *pivot = base;
    size_t less = 1;
    for (size_t i = 1; i < count; i++) {
        char *item = base + i * size;
        if (compare(item, pivot) < 0) {
            swap(base + less * size, item, size);
            less++;
        }
    }
    swap(base, base + (less - 1) * size, size);
    sort_range(base, less - 1, size, compare);
    sort_range(base + less * size, count - less, size, compare);
}

void qsort(void *base, size_t count, size_t size,
           int (*compare)(const void *, const void *)) {
    if (!base || count < 2 || size == 0 || !compare) {
        return;
    }
    sort_range((char *)base, count, size, compare);
}
