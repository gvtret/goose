#ifndef GS_STDIO_H
#define GS_STDIO_H

#include <stddef.h>
#include <stdarg.h>
#include <sys/types.h>

typedef struct gs_file FILE;

extern FILE *stdin;
extern FILE *stdout;
extern FILE *stderr;

#define EOF (-1)
#define _IOFBF 0
#define _IOLBF 1
#define _IONBF 2

FILE *fopen(const char *path, const char *mode);
FILE *fdopen(int fd, const char *mode);
int fclose(FILE *stream);
/* Streams the FILE's fd: the read buffer is dropped and the write buffer
 * flushed first, so the logical position matches the fd's after the seek. */
int fseeko(FILE *stream, off_t offset, int whence);
size_t fread(void *buf, size_t size, size_t count, FILE *stream);
size_t fwrite(const void *buf, size_t size, size_t count, FILE *stream);
int fflush(FILE *stream);
int ferror(FILE *stream);
int fputc(int c, FILE *stream);
int fputs(const char *s, FILE *stream);
int setvbuf(FILE *stream, char *buf, int mode, size_t size);
void flockfile(FILE *stream);
void funlockfile(FILE *stream);
int getc_unlocked(FILE *stream);

int printf(const char *fmt, ...);
int fprintf(FILE *stream, const char *fmt, ...);
int snprintf(char *buf, size_t size, const char *fmt, ...);
int vsnprintf(char *buf, size_t size, const char *fmt, va_list args);
int vfprintf(FILE *stream, const char *fmt, va_list args);

/* S7 shell surface (Task 5 implements): /bin/sh -c underneath; the
 * tests of both run outside chroot, where /bin/sh exists. */
FILE *popen(const char *command, const char *mode);
int pclose(FILE *stream);

int rename(const char *from, const char *to);

#endif
