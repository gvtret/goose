#include <stdlib.h>
#include <sys/random.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>

int main(void) {
    struct timespec a, b;
    if (clock_gettime(CLOCK_MONOTONIC, &a)) {
        return 1;
    }
    nanosleep(&(struct timespec){0, 10000000}, 0);
    if (clock_gettime(CLOCK_MONOTONIC, &b)) {
        return 2;
    }
    if (b.tv_nsec == a.tv_nsec && b.tv_sec == a.tv_sec) {
        return 3;
    }
    if (getpid() <= 0) {
        return 4;
    }
    if (!getenv("GS_TEST_ENV")) {
        return 5;
    }
    if (sysconf(_SC_PAGESIZE) < 4096) {
        return 6;
    }
    unsigned char r[16];
    if (getentropy(r, sizeof r)) {
        return 7;
    }
    srand(1);
    int x = rand();
    srand(1);
    if (rand() != x) {
        return 8;
    }
    struct rlimit rl;
    if (getrlimit(RLIMIT_STACK, &rl)) {
        return 9;
    }
    write(1, "ok time\n", 8);
    return 0;
}
