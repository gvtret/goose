#ifndef GS_TIME_H
#define GS_TIME_H

#include <sys/types.h>

typedef long time_t;

struct timespec {
    long tv_sec;
    long tv_nsec;
};

#define CLOCK_REALTIME 0
#define CLOCK_MONOTONIC 1

int clock_gettime(int clockid, struct timespec *tp);
int nanosleep(const struct timespec *request, struct timespec *remaining);
time_t time(time_t *result);

#endif
