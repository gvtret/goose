#include <time.h>
#include <sys/syscall.h>

#include <errno.h>

#include "internal.h"

static long checked(long result) {
    if (result < 0) {
        errno = (int)-result;
        return -1;
    }
    return result;
}

int clock_gettime(int clockid, struct timespec *tp) {
    return (int)checked(__gs_syscall6(SYS_clock_gettime, clockid, (long)tp,
                                      0, 0, 0, 0));
}

int nanosleep(const struct timespec *request, struct timespec *remaining) {
    return (int)checked(__gs_syscall6(SYS_nanosleep, (long)request,
                                      (long)remaining, 0, 0, 0, 0));
}

time_t time(time_t *result) {
    struct timespec tp;
    if (clock_gettime(CLOCK_REALTIME, &tp)) {
        return -1;
    }
    if (result) {
        *result = tp.tv_sec;
    }
    return tp.tv_sec;
}
