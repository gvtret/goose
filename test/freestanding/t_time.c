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
#if !defined(GS_TARGET_WINDOWS)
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
#endif
    write(1, "ok time\n", 8);
#if defined(GS_TARGET_WINDOWS)
    /* Time layer checks (design S8 4.6, Task 5):
     * - CLOCK_MONOTONIC: two reads are ordered (never go backwards).
     * - CLOCK_REALTIME: two reads are consistent (second >= first), and
     *   absolute (after the epoch shift an epoch error would still be
     *   self-consistent, so a 2001+ lower bound guards the shift).
     * - nanosleep via Sleep: elapsed >= requested, and <= requested +
     *   2 x GS_SLEEP_GRANULARITY_MS + 50 ms. */
    struct timespec ma, mb;
    struct timespec ra, rb;
    struct timespec rs, re;
    if (clock_gettime(CLOCK_MONOTONIC, &ma)) {
        return 10;
    }
    if (clock_gettime(CLOCK_MONOTONIC, &mb)) {
        return 11;
    }
    if (mb.tv_sec < ma.tv_sec ||
        (mb.tv_sec == ma.tv_sec && mb.tv_nsec < ma.tv_nsec)) {
        return 12;
    }
    if (clock_gettime(CLOCK_REALTIME, &ra)) {
        return 13;
    }
    if (ra.tv_sec <= 1000000000L) {
        /* Before 2001-09: an epoch-shift error (double subtraction of
         * 11644473600e9) stays self-consistent but wrong. */
        return 19;
    }
    if (clock_gettime(CLOCK_REALTIME, &rb)) {
        return 14;
    }
    if (rb.tv_sec < ra.tv_sec) {
        return 15;
    }
    const long req_ms = 20;
    struct timespec req = {0, req_ms * 1000000L};
    clock_gettime(CLOCK_MONOTONIC, &rs);
    if (nanosleep(&req, 0)) {
        return 16;
    }
    clock_gettime(CLOCK_MONOTONIC, &re);
    long elapsed_ms = (re.tv_sec - rs.tv_sec) * 1000L +
                      (re.tv_nsec - rs.tv_nsec) / 1000000L;
    if (elapsed_ms < req_ms) {
        return 17;
    }
    /* Sleep granularity: the default Windows system clock tick is
     * ~15.625 ms and timeBeginPeriod is not called anywhere, so Sleep
     * quantizes to that tick on real Windows (Wine is finer, ~1 ms).
     * Rounded up to 16 ms; the same constant feeds the t_sync/t_thread
     * tolerances in Task 6. */
    static const long GS_SLEEP_GRANULARITY_MS = 16;
    if (elapsed_ms > req_ms + 2 * GS_SLEEP_GRANULARITY_MS + 50) {
        return 18;
    }
    write(1, "ok windows: time\n", 17);
#endif
    return 0;
}
