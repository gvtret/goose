#ifndef GS_STDLIB_H
#define GS_STDLIB_H

#include <stddef.h>

void exit(int code) __attribute__((noreturn));
void _Exit(int code) __attribute__((noreturn));
void _exit(int code) __attribute__((noreturn));
void abort(void) __attribute__((noreturn));

int atexit(void (*function)(void));

void *malloc(size_t size);
void *calloc(size_t count, size_t size);
void *realloc(void *ptr, size_t size);
void *aligned_alloc(size_t alignment, size_t size);
void free(void *ptr);
void qsort(void *base, size_t count, size_t size,
           int (*compare)(const void *, const void *));

#define RAND_MAX 2147483647
char *getenv(const char *name);
int setenv(const char *name, const char *value, int overwrite);
int unsetenv(const char *name);
int rand(void);
void srand(unsigned int seed);

/* S7 surface (Task 5 implements system). */
int system(const char *command);

#endif
