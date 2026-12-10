#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>

#include <stddef.h>
#include <sys/types.h>

#include "core/lock.h"
#include "internal.h"

#define GS_BUFSIZE 4096u

#define GS_F_READ 0x01
#define GS_F_WRITE 0x02
#define GS_F_APPEND 0x04
#define GS_F_ERROR 0x08
#define GS_F_EOF 0x10
#define GS_F_UNBUF 0x20
#define GS_F_DYNAMIC 0x40
#define GS_F_OWNBUF 0x80

struct gs_file {
    int fd;
    int flags;
    unsigned char *buf;
    size_t cap;
    size_t len;
    size_t pos;
    gs_lock lock;
    unsigned long owner;
    int lock_count;
    struct gs_file *next;
};

static struct gs_file gs_stdin = {0, GS_F_READ, 0, 0, 0, 0, {0}, 0, 0, 0};
static struct gs_file gs_stdout = {1, GS_F_WRITE, 0, 0, 0, 0, {0}, 0, 0, 0};
static struct gs_file gs_stderr = {2, GS_F_WRITE | GS_F_UNBUF, 0, 0, 0, 0,
                                   {0}, 0, 0, 0};

FILE *stdin = &gs_stdin;
FILE *stdout = &gs_stdout;
FILE *stderr = &gs_stderr;

static struct gs_file *gs_streams;

static void file_lock(FILE *f) {
    /* The owner key is the record's monotonic id, not the record's
     * address: a detached thread's freed record can be handed to the
     * next pthread_create, and an address match would make a fresh
     * thread believe it holds a lock a dead owner took. */
    unsigned long self = __gs_tcb_id();
    if (f->owner == self) {
        f->lock_count++;
        return;
    }
    gs_lock_acquire(&f->lock);
    f->owner = self;
    f->lock_count = 1;
}

static void file_unlock(FILE *f) {
    if (--f->lock_count == 0) {
        f->owner = 0;
        gs_lock_release(&f->lock);
    }
}

static int write_all(int fd, const unsigned char *buf, size_t len) {
    size_t done = 0;
    while (done < len) {
        ssize_t n = write(fd, buf + done, len - done);
        if (n <= 0) {
            return -1;
        }
        done += (size_t)n;
    }
    return 0;
}

static int flush_unlocked(FILE *f) {
    if (!(f->flags & GS_F_WRITE) || f->len == 0) {
        return 0;
    }
    if (write_all(f->fd, f->buf, f->len)) {
        f->flags |= GS_F_ERROR;
        f->len = 0;
        return -1;
    }
    f->len = 0;
    return 0;
}

static int ensure_buffer(FILE *f) {
    if (f->flags & GS_F_UNBUF) {
        return 0;
    }
    if (!f->buf) {
        f->buf = (unsigned char *)malloc(GS_BUFSIZE);
        if (!f->buf) {
            f->flags |= GS_F_UNBUF;
            return 0;
        }
        f->cap = GS_BUFSIZE;
        /* GS_F_OWNBUF alone says the library may free the buffer: a
         * caller's buffer from setvbuf must survive fclose. */
        f->flags |= GS_F_OWNBUF;
    }
    return 0;
}

static int fill_unlocked(FILE *f) {
    if (f->pos < f->len) {
        return 1;
    }
    f->pos = f->len = 0;
    if (ensure_buffer(f)) {
        return 0;
    }
    ssize_t n = read(f->fd, f->buf, f->cap);
    if (n <= 0) {
        f->flags |= n == 0 ? GS_F_EOF : GS_F_ERROR;
        return 0;
    }
    f->len = (size_t)n;
    return 1;
}

FILE *fopen(const char *path, const char *mode) {
    int flags = 0;
    int acc = 0;
    for (const char *m = mode; *m; m++) {
        if (*m == 'r') {
            acc |= GS_F_READ;
        } else if (*m == 'w') {
            acc |= GS_F_WRITE;
        } else if (*m == 'a') {
            acc |= GS_F_WRITE | GS_F_APPEND;
        } else if (*m == '+') {
            acc |= GS_F_READ | GS_F_WRITE;
        }
    }
    if (!acc) {
        acc = GS_F_READ;
    }
    if (acc & GS_F_READ) {
        flags |= O_RDONLY;
    }
    if (acc & GS_F_WRITE) {
        flags |= O_WRONLY;
    }
    if (acc & GS_F_APPEND) {
        flags |= O_CREAT | O_APPEND;
    }
    if (acc & GS_F_READ && acc & GS_F_WRITE) {
        flags = O_RDWR | (flags & ~(O_RDONLY | O_WRONLY));
    }
    if (strchr(mode, 'w')) {
        flags |= O_CREAT | O_TRUNC;
    }

    int fd = open(path, flags, 0666);
    if (fd < 0) {
        return 0;
    }

    FILE *f = (FILE *)calloc(1, sizeof(FILE));
    if (!f) {
        close(fd);
        return 0;
    }
    f->fd = fd;
    f->flags = acc | GS_F_DYNAMIC;
    f->next = gs_streams;
    gs_streams = f;
    return f;
}

FILE *fdopen(int fd, const char *mode) {
    int acc = 0;
    for (const char *m = mode; *m; m++) {
        if (*m == 'r') {
            acc |= GS_F_READ;
        } else if (*m == 'w') {
            acc |= GS_F_WRITE;
        } else if (*m == 'a') {
            acc |= GS_F_WRITE | GS_F_APPEND;
        } else if (*m == '+') {
            acc |= GS_F_READ | GS_F_WRITE;
        }
    }
    if (!acc) {
        acc = GS_F_READ;
    }
    FILE *f = (FILE *)calloc(1, sizeof(FILE));
    if (!f) {
        return 0;
    }
    f->fd = fd;
    f->flags = acc | GS_F_DYNAMIC;
    f->next = gs_streams;
    gs_streams = f;
    return f;
}

int fclose(FILE *f) {
    if (!f) {
        return -1;
    }
    int result = 0;
    file_lock(f);
    if (f->flags & GS_F_WRITE) {
        result = flush_unlocked(f);
    }
    file_unlock(f);
    if (f->buf && (f->flags & GS_F_OWNBUF)) {
        free(f->buf);
    }
    close(f->fd);

    if (f->flags & GS_F_DYNAMIC) {
        struct gs_file **link = &gs_streams;
        while (*link && *link != f) {
            link = &(*link)->next;
        }
        if (*link == f) {
            *link = f->next;
        }
        free(f);
    }
    return result;
}

size_t fread(void *buf, size_t size, size_t count, FILE *f) {
    size_t total = size * count;
    if (total == 0) {
        return 0;
    }
    file_lock(f);
    if (f->flags & GS_F_UNBUF) {
        ssize_t n = read(f->fd, buf, total);
        if (n < 0) {
            f->flags |= GS_F_ERROR;
            n = 0;
        } else if (n == 0) {
            f->flags |= GS_F_EOF;
        }
        file_unlock(f);
        return (size_t)n / size;
    }
    ensure_buffer(f);
    size_t got = 0;
    while (got < total) {
        if (f->pos == f->len && !fill_unlocked(f)) {
            break;
        }
        size_t take = f->len - f->pos;
        if (take > total - got) {
            take = total - got;
        }
        memcpy((char *)buf + got, f->buf + f->pos, take);
        f->pos += take;
        got += take;
    }
    file_unlock(f);
    return got / size;
}

size_t fwrite(const void *buf, size_t size, size_t count, FILE *f) {
    size_t total = size * count;
    if (total == 0) {
        return 0;
    }
    file_lock(f);
    ensure_buffer(f);
    size_t wrote = 0;
    if (f->flags & GS_F_UNBUF) {
        if (write_all(f->fd, (const unsigned char *)buf, total) == 0) {
            wrote = total;
        } else {
            f->flags |= GS_F_ERROR;
        }
    } else {
        const unsigned char *p = (const unsigned char *)buf;
        while (wrote < total) {
            if (f->len == f->cap && flush_unlocked(f)) {
                f->flags |= GS_F_ERROR;
                break;
            }
            f->buf[f->len++] = p[wrote++];
        }
    }
    file_unlock(f);
    return wrote / size;
}

/* Seeks the FILE's fd: a write buffer is flushed first, a read buffer is
 * dropped after the seek, so the logical position matches the fd's. SEEK_CUR
 * adjusts from the logical position, which on a buffered read stream is the
 * fd's position minus the bytes the buffer still holds. */
int fseeko(FILE *f, off_t offset, int whence) {
    if (!f) {
        errno = EBADF;
        return -1;
    }
    file_lock(f);
    if ((f->flags & GS_F_WRITE) && flush_unlocked(f)) {
        f->flags |= GS_F_ERROR;
        file_unlock(f);
        errno = EIO;
        return -1;
    }
    off_t res;
    if (whence == SEEK_CUR) {
        off_t cur = lseek(f->fd, 0, SEEK_CUR);
        if (cur < 0) {
            file_unlock(f);
            return -1;
        }
        res = lseek(f->fd, cur - (off_t)(f->len - f->pos) + offset, SEEK_SET);
    } else {
        res = lseek(f->fd, offset, whence);
    }
    if (res < 0) {
        file_unlock(f);
        return -1;
    }
    f->pos = 0;
    f->len = 0;
    f->flags &= ~(unsigned)GS_F_EOF;
    file_unlock(f);
    return 0;
}

int fflush(FILE *f) {
    if (!f) {
        int result = 0;
        FILE *all[] = {stdin, stdout, stderr};
        for (size_t i = 0; i < sizeof all / sizeof all[0]; i++) {
            if (fflush(all[i])) {
                result = -1;
            }
        }
        for (FILE *p = gs_streams; p; p = p->next) {
            if (fflush(p)) {
                result = -1;
            }
        }
        return result;
    }
    file_lock(f);
    int result = flush_unlocked(f);
    file_unlock(f);
    return result;
}

int ferror(FILE *f) {
    return (f->flags & GS_F_ERROR) != 0;
}

int fputc(int c, FILE *f) {
    file_lock(f);
    ensure_buffer(f);
    if (f->flags & GS_F_UNBUF) {
        unsigned char byte = (unsigned char)c;
        if (write_all(f->fd, &byte, 1)) {
            f->flags |= GS_F_ERROR;
            file_unlock(f);
            return EOF;
        }
    } else {
        if (f->len == f->cap && flush_unlocked(f)) {
            f->flags |= GS_F_ERROR;
            file_unlock(f);
            return EOF;
        }
        f->buf[f->len++] = (unsigned char)c;
    }
    file_unlock(f);
    return c;
}

int fputs(const char *s, FILE *f) {
    /* One lock for the whole call: fputc locks recursively, but another
     * thread must not interleave its output halfway through a string. */
    file_lock(f);
    while (*s) {
        if (fputc(*s++, f) == EOF) {
            file_unlock(f);
            return EOF;
        }
    }
    file_unlock(f);
    return 0;
}

int setvbuf(FILE *f, char *buf, int mode, size_t size) {
    file_lock(f);
    if (mode == _IONBF) {
        if (f->buf && (f->flags & GS_F_OWNBUF)) {
            free(f->buf);
        }
        f->buf = 0;
        f->cap = f->len = f->pos = 0;
        f->flags |= GS_F_UNBUF;
        f->flags &= ~GS_F_OWNBUF;
    } else {
        f->flags &= ~GS_F_UNBUF;
        if (buf && size) {
            if (f->buf && (f->flags & GS_F_OWNBUF)) {
                free(f->buf);
            }
            /* The buffer belongs to the caller, so only the library
             * allocated one is ever freed. */
            f->buf = (unsigned char *)buf;
            f->cap = size;
            f->flags &= ~GS_F_OWNBUF;
        }
    }
    file_unlock(f);
    return 0;
}

void flockfile(FILE *f) {
    file_lock(f);
}

void funlockfile(FILE *f) {
    file_unlock(f);
}

int getc_unlocked(FILE *f) {
    if (f->flags & GS_F_UNBUF) {
        unsigned char c;
        ssize_t n = read(f->fd, &c, 1);
        if (n <= 0) {
            f->flags |= n == 0 ? GS_F_EOF : GS_F_ERROR;
            return EOF;
        }
        return c;
    }
    if (f->pos == f->len && !fill_unlocked(f)) {
        return EOF;
    }
    return f->buf[f->pos++];
}
