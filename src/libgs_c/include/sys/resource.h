#ifndef GS_SYS_RESOURCE_H
#define GS_SYS_RESOURCE_H

struct rlimit {
    unsigned long rlim_cur;
    unsigned long rlim_max;
};

#define RLIMIT_STACK 3

/* The kernel reports an unlimited limit as the all-ones unsigned long. */
#define RLIM_INFINITY (~0ul)

int getrlimit(int resource, struct rlimit *limit);

#endif
