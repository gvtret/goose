#ifndef GS_TIME_H
#define GS_TIME_H

#include <sys/types.h>

/* On windows the <stddef.h> chain has already declared the runtime's
 * 64-bit time_t (corecrt.h): a plain long here would conflict, and on
 * LLP64 would also be only 32 bits - the runtime's type serves. */
#if !defined(_WIN32)
typedef long time_t;
#endif

struct timespec {
    time_t tv_sec;
    long tv_nsec;
};

#define CLOCK_REALTIME 0
#define CLOCK_MONOTONIC 1

int clock_gettime(int clockid, struct timespec *tp);
int nanosleep(const struct timespec *request, struct timespec *remaining);
time_t time(time_t *result);

#endif
