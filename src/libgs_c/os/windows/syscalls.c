/* The exit of the x86_64-windows target, as far as Task 2 needs it:
 * crt0 calls exit(ret) after main, and ExitProcess ends the process.
 * The full windows exit path - atexit LIFO, stdio flush, _exit, abort,
 * gs_panic - lands with the syscalls layer in Task 3 and replaces this
 * file's body. */
#include <win/win_base.h>

void exit(int code)
{
    ExitProcess((UINT)code);
}

/* mingw gcc emits `call __main` at the start of every function named
 * main (the CRT's constructor runner); with -nostdlib nothing provides
 * it (spike Task 1: the probe had no main, the first fixture does).
 * There are no constructors to run, so a no-op is the whole story. */
void __main(void)
{
}

