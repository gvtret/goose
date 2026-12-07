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

/* Access check used by the process surface (Task 5): faccessat-based on
 * both targets; F_OK/R_OK/W_OK/X_OK match the kernel's mode bits. */
#define F_OK 0
#define R_OK 4
#define W_OK 2
#define X_OK 1

int access(const char *path, int mode);

/* S7 process surface (Task 5 implements): fork through
 * clone(SIGCHLD, 0) via per-arch trampolines, exec* wrappers, pipe
 * through pipe2, waitpid/wait through wait4, dup2 via dup2/dup3,
 * system/popen through /bin/sh -c. isatty succeeds only on a tty
 * (Task 6). */
int pipe(int fds[2]);
pid_t fork(void);
int isatty(int fd);
int execv(const char *path, char *const argv[]);
int execve(const char *path, char *const argv[], char *const envp[]);
int execl(const char *path, const char *arg0, ...);
int execvp(const char *file, char *const argv[]);
pid_t waitpid(pid_t pid, int *status, int options);
pid_t wait(int *status);
int dup2(int oldfd, int newfd);
int system(const char *command);

extern char **environ;

#endif
