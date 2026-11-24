#ifndef GS_UNISTD_H
#define GS_UNISTD_H

#include <sys/types.h>

extern char **environ;

ssize_t write(int fd, const void *buf, size_t count);
void _exit(int code);
void pause(void);
long syscall(long number, ...);

#endif
