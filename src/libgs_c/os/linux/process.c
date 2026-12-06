#include <stdlib.h>
#include <sched.h>
#include <sys/random.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <errno.h>
#include <stddef.h>

#include "internal.h"

#define AT_PAGESZ 6

static long checked(long result) {
    if (result < 0) {
        errno = (int)-result;
        return -1;
    }
    return result;
}

pid_t getpid(void) {
    return (pid_t)checked(__gs_syscall6(SYS_getpid, 0, 0, 0, 0, 0, 0));
}

pid_t getppid(void) {
    return (pid_t)checked(__gs_syscall6(SYS_getppid, 0, 0, 0, 0, 0, 0));
}

int sched_yield(void) {
    return (int)checked(__gs_syscall6(SYS_sched_yield, 0, 0, 0, 0, 0, 0));
}

static long auxv_value(unsigned long type) {
    if (!__gs_auxv) {
        return -1;
    }
    for (unsigned long *entry = __gs_auxv; entry[0]; entry += 2) {
        if (entry[0] == type) {
            return (long)entry[1];
        }
    }
    return -1;
}

long sysconf(int name) {
    if (name == _SC_PAGESIZE) {
        long size = auxv_value(AT_PAGESZ);
        return size > 0 ? size : 4096;
    }
    if (name == _SC_NPROCESSORS_ONLN) {
        unsigned char mask[128];
        long result = __gs_syscall6(SYS_sched_getaffinity, 0,
                                    (long)sizeof mask, (long)mask, 0, 0, 0);
        if (result < 0) {
            return 1;
        }
        int count = 0;
        for (size_t i = 0; i < sizeof mask; i++) {
            for (int bit = 0; bit < 8; bit++) {
                count += (mask[i] >> bit) & 1;
            }
        }
        return count > 0 ? count : 1;
    }
    return -1;
}

int getentropy(void *buf, size_t size) {
    size_t done = 0;
    while (done < size) {
        long result = __gs_syscall6(SYS_getrandom, (long)buf + (long)done,
                                    (long)(size - done), 0, 0, 0, 0);
        if (result < 0) {
            errno = (int)-result;
            return -1;
        }
        if (result == 0) {
            errno = EIO;
            return -1;
        }
        done += (size_t)result;
    }
    return 0;
}

int getrlimit(int resource, struct rlimit *limit) {
    return (int)checked(__gs_syscall6(SYS_getrlimit, resource, (long)limit,
                                      0, 0, 0, 0));
}

int setrlimit(int resource, const struct rlimit *limit) {
    return (int)checked(__gs_syscall6(SYS_setrlimit, resource, (long)limit,
                                      0, 0, 0, 0));
}

static unsigned int gs_rand_state;

void srand(unsigned int seed) {
    gs_rand_state = seed;
}

int rand(void) {
    gs_rand_state = gs_rand_state * 1103515245u + 12345u;
    return (int)((gs_rand_state >> 1) & RAND_MAX);
}
