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
/* Blocks until a signal is delivered, then returns -1 with errno
 * EINTR. The kernel has no pause syscall on aarch64, so the
 * implementation there waits in ppoll (os/linux/syscalls.c); the
 * declaration and the contract are the same on both targets. */
int pause(void);
long syscall(long number, ...);

/* S7 process surface (Task 5 implements): fork through
 * clone(SIGCHLD, 0) via per-arch trampolines, exec* wrappers, pipe
 * through pipe2. isatty succeeds only on a tty (Task 6). */
int pipe(int fds[2]);
pid_t fork(void);
int isatty(int fd);
int execv(const char *path, char *const argv[]);
int execve(const char *path, char *const argv[], char *const envp[]);
int execl(const char *path, const char *arg0, ...);
int execvp(const char *file, char *const argv[]);

extern char **environ;

#endif
