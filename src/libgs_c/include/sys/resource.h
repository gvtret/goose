#ifndef GS_SYS_RESOURCE_H
#define GS_SYS_RESOURCE_H

struct rlimit {
    unsigned long rlim_cur;
    unsigned long rlim_max;
};

#define RLIMIT_STACK 3

int getrlimit(int resource, struct rlimit *limit);

#endif
