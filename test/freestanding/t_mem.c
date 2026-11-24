#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

int main(void) {
    void *p = malloc(24);
    if (!p || ((unsigned long)p & 15)) {
        return 1;
    }
    for (int i = 0; i < 24; i++) {
        ((char *)p)[i] = 0;
    }
    char *q = realloc(p, 64);
    if (!q) {
        return 2;
    }
    char *z = calloc(8, 8);
    if (!z || z[63] != 0) {
        return 3;
    }
    free(q);
    free(z);

    char b[32];
    memcpy(b, "abc", 4);
    if (strcmp(b, "abc") || strlen(b) != 3) {
        return 4;
    }
    memmove(b + 1, b, 4);
    if (strcmp(b, "aabc")) {
        return 5;
    }

    void *r = mmap(0, 4096, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (r == MAP_FAILED) {
        return 6;
    }
    *(int *)r = 7;
    if (mprotect(r, 4096, PROT_READ)) {
        return 7;
    }
    if (munmap(r, 4096)) {
        return 8;
    }

    write(1, "ok mem\n", 7);
    return 0;
}
