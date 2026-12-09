/* The exit path of the x86_64-windows target.
 *
 * exit -> atexit handlers LIFO -> fflush(NULL) -> _exit -> ExitProcess.
 * _exit -> ExitProcess. abort/gs_panic -> ExitProcess with a code.
 * The atexit mechanics are ported from os/linux/syscalls.c (S7): a
 * fixed 32-slot array. Windows shares the same array; it is not
 * duplicated because this is the only syscalls.c compiled for the
 * windows target (Linux keeps its own). */
#include <win/win_base.h>
#include <stdio.h>
#include <stdlib.h>
#include "internal.h"

/* fflush lives in stdio/file.c (Task 4). Keep it optional so exit still
 * links on images without the stdio layer. */
extern int fflush(FILE *stream) __attribute__((weak));

static void call_fflush(void) {
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Waddress"
    if (fflush) {
        fflush(0);
    }
#pragma GCC diagnostic pop
}

static void (*gs_atexit_fns[32])(void);
static int gs_atexit_count;

int atexit(void (*function)(void)) {
    if (!function) {
        return -1;
    }
    if (gs_atexit_count >= 32) {
        /* Overflow: not handled here (ponytail: add dynamic list when needed). */
        return -1;
    }
    gs_atexit_fns[gs_atexit_count++] = function;
    return 0;
}

void _exit(int code) {
    ExitProcess((UINT)code);
}

void _Exit(int code) {
    _exit(code);
}

void exit(int code) {
    while (gs_atexit_count > 0) {
        void (*fn)(void) = gs_atexit_fns[--gs_atexit_count];
        if (fn) {
            fn();
        }
    }
    call_fflush();
    _exit(code);
}

void abort(void) {
    _exit(134);
}

void gs_panic(const char *msg) {
    (void)msg;
    _exit(134);
}

/* mingw gcc emits `call __main` at the start of every function named
 * main (the CRT's constructor runner); with -nostdlib nothing provides
 * it (spike Task 1: the probe had no main, the first fixture does).
 * There are no constructors to run, so a no-op is the whole story. */
void __main(void) {
}
