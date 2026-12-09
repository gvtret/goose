/* The time layer of the x86_64-windows target (design S8 4.6):
 * CLOCK_MONOTONIC = QueryPerformanceCounter / Frequency, converted to
 * nanoseconds with overflow-safe integer math (no floating point, no
 * multiplication of the counter by a large factor); CLOCK_REALTIME =
 * GetSystemTimePreciseAsFileTime (FILETIME 100ns since 1601) shifted
 * to the Unix epoch by 11644473600e9 100ns intervals; nanosleep =
 * Sleep(ms) with documented granularity; time() goes through REALTIME.
 * Imports: kernel32 only. */
#include <win/win_base.h>

#include <errno.h>
#include <time.h>
#include "internal.h"

/* FILETIME epoch shift: 100ns intervals between 1601-01-01 and
 * 1970-01-01. */
static const unsigned long long GS_FILETIME_EPOCH_100NS = 11644473600ULL * 10000000ULL;

static int clock_realtime(struct timespec *tp) {
    FILETIME ft;
    unsigned long long t;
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
        /* Overflow-safe conversion of counter ticks to (seconds,
         * nanoseconds): split the division so the counter is never
         * multiplied by a large factor. counter = whole seconds in
         * ticks + remainder ticks; convert each separately. rem < f,
         * so rem * 1e9 fits in unsigned long long for any realistic QPC
         * frequency (f < ~1.8e10 Hz); that bound is documented and
         * holds on all current hardware. */
        unsigned long long c = (unsigned long long)counter.quad;
        unsigned long long f = (unsigned long long)freq.quad;
        unsigned long long whole = c / f;            /* seconds in ticks */
        unsigned long long rem = c % f;              /* remaining ticks, rem < f */
        unsigned long long ns = rem * 1000000000ULL / f;
        tp->tv_sec = (time_t)whole;
        tp->tv_nsec = (long)ns;
        if (tp->tv_nsec >= 1000000000L) {
            tp->tv_sec += tp->tv_nsec / 1000000000L;
            tp->tv_nsec %= 1000000000L;
        }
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
     * realtime primitive on this target). */
    unsigned long long total_ms =
        (unsigned long long)request->tv_sec * 1000ULL +
        (unsigned long long)(request->tv_nsec + 999999ULL) / 1000000ULL;
    if (total_ms == 0 && (request->tv_sec != 0 || request->tv_nsec != 0)) {
        total_ms = 1;
    }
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