#ifndef GS_SYS_RESOURCE_H
#define GS_SYS_RESOURCE_H

/* The kernel's struct rlimit carries unsigned long words on both 64-bit
 * architectures; rlim_t names that width the POSIX way. */
typedef unsigned long rlim_t;

struct rlimit {
    rlim_t rlim_cur;
    rlim_t rlim_max;
};

#define RLIMIT_STACK 3

/* The kernel reports an unlimited limit as the all-ones unsigned long. */
#define RLIM_INFINITY (~0ul)

int getrlimit(int resource, struct rlimit *limit);
int setrlimit(int resource, const struct rlimit *limit);

#endif
