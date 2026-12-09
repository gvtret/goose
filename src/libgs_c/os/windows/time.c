/* The time layer of the x86_64-windows target (design S8 4.6):
 * CLOCK_MONOTONIC = QueryPerformanceCounter / Frequency, converted to
 * nanoseconds with overflow-safe integer math (no floating point, no
 * multiplication of the counter by a large factor); CLOCK_REALTIME =
 * GetSystemTimePreciseAsFileTime (FILETIME 100ns since 1601, Windows 8
 * or newer) shifted to the Unix epoch by 11644473600e9 100ns intervals;
 * nanosleep = Sleep(ms) with the documented ms granularity (not a
 * realtime primitive); time() goes through REALTIME and returns the
 * time in seconds. Imports: kernel32 only. */
#include <win/win_base.h>

#include <errno.h>
#include <time.h>

/* FILETIME epoch shift: 100ns intervals between 1601-01-01 and
 * 1970-01-01. */
static const unsigned long long GS_FILETIME_EPOCH_100NS = 11644473600ULL * 10000000ULL;

static int clock_realtime(struct timespec *tp) {
    FILETIME ft;
    unsigned long long t;
    /* GetSystemTimePreciseAsFileTime is available since Windows 8; the
     * design minimum for this target is Win8+, and no
     * GetSystemTimeAsFileTime fallback is provided. */
    GetSystemTimePreciseAsFileTime(&ft);
    t = ((unsigned long long)ft.high << 32) | ft.low;
    if (t < GS_FILETIME_EPOCH_100NS) {
        tp->tv_sec = 0;
        tp->tv_nsec = 0;
        return 0;
    }
    t -= GS_FILETIME_EPOCH_100NS;
    tp->tv_sec = (time_t)(t / 10000000ULL);
    tp->tv_nsec = (long)((t % 10000000ULL) * 100ULL);
    return 0;
}

int clock_gettime(int clockid, struct timespec *tp) {
    if (!tp) {
        errno = EINVAL;
        return -1;
    }
    if (clockid == CLOCK_MONOTONIC) {
        LARGE_INTEGER counter;
        LARGE_INTEGER freq;
        if (!QueryPerformanceCounter(&counter) || !QueryPerformanceFrequency(&freq)) {
            errno = EIO;
            return -1;
        }
        if (freq.quad <= 0) {
            errno = EIO;
            return -1;
        }
        /* rem * 1e9 must fit in unsigned long long; that holds while
         * f <= 18446744073 Hz (~1.8446744073e10). Documented QPC
         * frequencies are orders of magnitude lower (10 MHz on Wine
         * and current Windows), and a higher reading means the
         * conversion below would overflow. */
        if ((unsigned long long)freq.quad > 18446744073ULL) {
            errno = EIO;
            return -1;
        }
        /* Overflow-safe conversion of counter ticks to (seconds,
         * nanoseconds): split the division so the counter is never
         * multiplied by a large factor. counter = whole seconds in
         * ticks + remainder ticks; convert each separately. rem < f,
         * so rem * 1e9 fits in unsigned long long for any frequency
         * within the guarded bound above, and the quotient ns is
         * therefore always < 1e9 - no further normalization needed. */
        unsigned long long c = (unsigned long long)counter.quad;
        unsigned long long f = (unsigned long long)freq.quad;
        unsigned long long whole = c / f;            /* seconds in ticks */
        unsigned long long rem = c % f;              /* remaining ticks, rem < f */
        unsigned long long ns = rem * 1000000000ULL / f;
        tp->tv_sec = (time_t)whole;
        tp->tv_nsec = (long)ns;
        return 0;
    }
    if (clockid == CLOCK_REALTIME) {
        return clock_realtime(tp);
    }
    errno = EINVAL;
    return -1;
}

int nanosleep(const struct timespec *request, struct timespec *remaining) {
    if (!request || request->tv_sec < 0 || request->tv_nsec < 0
        || request->tv_nsec >= 1000000000L) {
        errno = EINVAL;
        return -1;
    }
    /* Sleep(ms) granularity: requested total rounded up to the next
     * millisecond (documented ms granularity; nanosleep is not a
     * realtime primitive on this target). Limits: Sleep takes a DWORD,
     * so requests at or above ~49.7 days are truncated (tv_sec beyond
     * that range is out of contract for this layer and not supported);
     * a zero request becomes Sleep(0), which yields the timeslice. */
    unsigned long long total_ms =
        (unsigned long long)request->tv_sec * 1000ULL +
        (unsigned long long)(request->tv_nsec + 999999ULL) / 1000000ULL;
    Sleep((DWORD)total_ms);
    if (remaining) {
        remaining->tv_sec = 0;
        remaining->tv_nsec = 0;
    }
    return 0;
}

time_t time(time_t *result) {
    struct timespec tp;
    if (clock_gettime(CLOCK_REALTIME, &tp)) {
        return (time_t)-1;
    }
    if (result) {
        *result = tp.tv_sec;
    }
    return tp.tv_sec;
}
