#include <stdlib.h>
#include <sched.h>
#include <sys/random.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "internal.h"

#define AT_PAGESZ 6

static long checked(long result);
#define GS_PIPE_BUF_SIZE 4096
#define GS_POPEN_TABLE 16

/* The child continuation of fork: the per-arch trampoline calls it right
 * after clone so the child returns to C with a clean C-level hook here. */
int __gs_fork_child(void) {
    return 0;
}

pid_t fork(void) {
    return (pid_t)checked(__gs_fork());
}

int execve(const char *path, char *const argv[], char *const envp[]) {
    return (int)checked(__gs_syscall6(SYS_execve, (long)path, (long)argv,
                                      (long)envp, 0, 0, 0));
}

int execv(const char *path, char *const argv[]) {
    return execve(path, argv, environ);
}

int execl(const char *path, const char *arg0, ...) {
    char *argv[GS_PIPE_BUF_SIZE / sizeof(char *)];
    int argc = 0;
    va_list ap;
    va_start(ap, arg0);
    argv[argc++] = (char *)arg0;
    while (argc < (int)(sizeof argv / sizeof argv[0]) - 1) {
        const char *a = va_arg(ap, const char *);
        if (a == NULL) {
            break;
        }
        argv[argc++] = (char *)a;
    }
    va_end(ap);
    argv[argc] = NULL;
    return execve(path, argv, environ);
}

int execvp(const char *file, char *const argv[]) {
    if (strchr(file, '/')) {
        return execve(file, argv, environ);
    }
    const char *path = getenv("PATH");
    if (!path || !*path) {
        path = "/bin:/usr/bin";
    }
    int saved_errno = ENOENT;
    char buf[4096];
    const char *cursor = path;
    for (;;) {
        const char *end = strchr(cursor, ':');
        size_t dirlen = end ? (size_t)(end - cursor) : strlen(cursor);
        if (dirlen > 0) {
            size_t need = dirlen + 1 + strlen(file) + 1;
            if (need <= sizeof buf) {
                memcpy(buf, cursor, dirlen);
                buf[dirlen] = '/';
                strcpy(buf + dirlen + 1, file);
                int rc = execve(buf, argv, environ);
                int err = errno;
                if (rc == 0) {
                    return rc; /* execve did not return: unreachable */
                }
                if (err == EACCES) {
                    saved_errno = EACCES;
                } else if (err == ENOENT) {
                    saved_errno = ENOENT;
                }
            }
        }
        if (!end) {
            break;
        }
        cursor = end + 1;
    }
    errno = saved_errno;
    return -1;
}

pid_t waitpid(pid_t pid, int *status, int options) {
    return (pid_t)checked(__gs_syscall6(SYS_wait4, (long)pid,
                                        (long)status, (long)options, 0, 0, 0));
}

pid_t wait(int *status) {
    return waitpid(-1, status, 0);
}

int pipe(int fds[2]) {
    return (int)checked(__gs_syscall6(SYS_pipe2, (long)fds, 0, 0, 0, 0, 0));
}

int dup2(int oldfd, int newfd) {
    /* POSIX: when oldfd == newfd return newfd without closing it, after
     * validating oldfd. */
    if (oldfd == newfd) {
        if (fcntl(oldfd, F_GETFD) < 0) {
            return -1;
        }
        return newfd;
    }
#if defined(__x86_64__)
    return (int)checked(__gs_syscall6(SYS_dup2, oldfd, newfd, 0, 0, 0, 0));
#elif defined(__aarch64__)
    /* aarch64 has no dup2 syscall; dup3 with flags == 0 is dup2. */
    return (int)checked(__gs_syscall6(SYS_dup3, oldfd, newfd, 0, 0, 0, 0));
#else
#error "libgs_c: unknown architecture for dup2"
#endif
}

static struct {
    FILE *stream;
    pid_t pid;
} gs_popen_table[GS_POPEN_TABLE];

static size_t gs_popen_count;

static int gs_popen_add(FILE *stream, pid_t pid) {
    if (gs_popen_count >= GS_POPEN_TABLE) {
        return -1;
    }
    gs_popen_table[gs_popen_count].stream = stream;
    gs_popen_table[gs_popen_count].pid = pid;
    gs_popen_count++;
    return 0;
}

static int gs_popen_find(FILE *stream) {
    for (size_t i = 0; i < gs_popen_count; i++) {
        if (gs_popen_table[i].stream == stream) {
            return (int)i;
        }
    }
    return -1;
}

static void gs_popen_remove(int index) {
    gs_popen_table[index] = gs_popen_table[gs_popen_count - 1];
    gs_popen_count--;
}

FILE *popen(const char *command, const char *mode) {
    if (!command || (strcmp(mode, "r") != 0 && strcmp(mode, "w") != 0)) {
        errno = EINVAL;
        return NULL;
    }
    int fds[2];
    if (pipe(fds) < 0) {
        return NULL;
    }
    pid_t pid = fork();
    if (pid < 0) {
        close(fds[0]);
        close(fds[1]);
        return NULL;
    }
    if (pid == 0) {
        /* child: one end of the pipe becomes stdout/stdin of /bin/sh. */
        if (strcmp(mode, "r") == 0) {
            close(fds[0]);
            dup2(fds[1], 1);
            close(fds[1]);
        } else {
            close(fds[1]);
            dup2(fds[0], 0);
            close(fds[0]);
        }
        execl("/bin/sh", "sh", "-c", command, (char *)NULL);
        _exit(127);
    }
    /* parent: close the child's end, wrap the other end in a FILE,
     * and record the pairing. pclose must wait for exactly this pid. */
    int keepfd;
    if (strcmp(mode, "r") == 0) {
        close(fds[1]);
        keepfd = fds[0];
    } else {
        close(fds[0]);
        keepfd = fds[1];
    }
    FILE *stream = fdopen(keepfd, mode);
    if (!stream || gs_popen_add(stream, pid) < 0) {
        if (stream) {
            fclose(stream);
        } else {
            close(keepfd);
        }
        int status;
        waitpid(pid, &status, 0);
        return NULL;
    }
    return stream;
}

int pclose(FILE *stream) {
    if (!stream) {
        errno = ECHILD;
        return -1;
    }
    int index = gs_popen_find(stream);
    if (index < 0) {
        errno = ECHILD;
        return -1;
    }
    pid_t pid = gs_popen_table[index].pid;
    gs_popen_remove(index);
    int status = fclose(stream) == 0 ? 0 : -1;
    int rc = waitpid(pid, &status, 0);
    if (rc < 0) {
        return -1;
    }
    return status;
}

int access(const char *path, int mode) {
    return (int)checked(__gs_syscall6(SYS_faccessat, AT_FDCWD, (long)path,
                                      (long)mode, 0, 0, 0));
}

int system(const char *command) {
    if (!command) {
        return access("/bin/sh", X_OK) == 0 ? 1 : 0;
    }
    pid_t pid = fork();
    if (pid < 0) {
        return -1;
    }
    if (pid == 0) {
        execl("/bin/sh", "sh", "-c", command, (char *)NULL);
        _exit(127);
    }
    int status = 0;
    if (waitpid(pid, &status, 0) < 0) {
        return -1;
    }
    return status;
}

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
