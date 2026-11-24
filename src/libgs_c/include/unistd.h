#ifndef GS_UNISTD_H
#define GS_UNISTD_H

#include <stddef.h>
#include <sys/types.h>

#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

ssize_t write(int fd, const void *buf, size_t count);
ssize_t read(int fd, void *buf, size_t count);
int close(int fd);
off_t lseek(int fd, off_t offset, int whence);

#define _SC_PAGESIZE 30
#define _SC_NPROCESSORS_ONLN 84

pid_t getpid(void);
pid_t getppid(void);
long sysconf(int name);

int unlink(const char *path);
int rmdir(const char *path);
int rename(const char *from, const char *to);
ssize_t readlink(const char *path, char *buf, size_t size);
int fsync(int fd);

void _exit(int code) __attribute__((noreturn));
int pause(void);
long syscall(long number, ...);

extern char **environ;

#endif
