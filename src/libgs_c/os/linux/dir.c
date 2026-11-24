#include <dirent.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <errno.h>
#include <stddef.h>

#include "internal.h"

#define GS_DIR_BUFSIZE 4096u

struct gs_dirent64 {
    unsigned long d_ino;
    long d_off;
    unsigned short d_reclen;
    unsigned char d_type;
    char d_name[];
};

struct gs_dir {
    int fd;
    unsigned char *buf;
    size_t cap;
    size_t pos;
    size_t len;
    struct dirent entry;
};

DIR *opendir(const char *path) {
    int fd = open(path, O_RDONLY | O_DIRECTORY);
    if (fd < 0) {
        return 0;
    }
    DIR *dir = (DIR *)calloc(1, sizeof(DIR));
    if (!dir) {
        close(fd);
        return 0;
    }
    dir->buf = (unsigned char *)malloc(GS_DIR_BUFSIZE);
    if (!dir->buf) {
        close(fd);
        free(dir);
        return 0;
    }
    dir->fd = fd;
    dir->cap = GS_DIR_BUFSIZE;
    return dir;
}

struct dirent *readdir(DIR *dir) {
    for (;;) {
        if (dir->pos >= dir->len) {
            long n = __gs_syscall6(SYS_getdents64, dir->fd, (long)dir->buf,
                                   (long)dir->cap, 0, 0, 0);
            if (n < 0) {
                errno = (int)-n;
                return 0;
            }
            if (n == 0) {
                return 0;
            }
            dir->len = (size_t)n;
            dir->pos = 0;
        }
        if (dir->len - dir->pos < sizeof(struct gs_dirent64)) {
            return 0;
        }
        struct gs_dirent64 *raw =
            (struct gs_dirent64 *)(void *)(dir->buf + dir->pos);
        if (raw->d_reclen == 0) {
            return 0;
        }
        dir->pos += raw->d_reclen;
        dir->entry.d_ino = raw->d_ino;
        dir->entry.d_off = raw->d_off;
        dir->entry.d_reclen = raw->d_reclen;
        dir->entry.d_type = raw->d_type;
        size_t name_len = raw->d_reclen - offsetof(struct gs_dirent64, d_name);
        if (name_len > sizeof(dir->entry.d_name) - 1) {
            name_len = sizeof(dir->entry.d_name) - 1;
        }
        memcpy(dir->entry.d_name, raw->d_name, name_len);
        dir->entry.d_name[name_len] = 0;
        return &dir->entry;
    }
}

int closedir(DIR *dir) {
    if (!dir) {
        return -1;
    }
    close(dir->fd);
    free(dir->buf);
    free(dir);
    return 0;
}
