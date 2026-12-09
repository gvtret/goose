#include <errno.h>
#include <stdint.h>
#include <unistd.h>

#ifdef GS_TARGET_WINDOWS
#include <pthread.h>
#endif

/*
 * Main-thread TLS: .tdata is copied, .tbss is zeroed, and errno lives in
 * the same block. The failing calls at the end check that the wrappers
 * report the kernel's -errno through errno, and that a successful call
 * leaves errno alone. The auxiliary vector check pins the argument order
 * of __gs_start_c: a swap with stack_top would leave __gs_auxv pointing
 * at argc. (Linux branch; the windows branch below proves the same
 * user-visible TLS contract over the emutls provider.)
 */

static __thread int a = 42;
static __thread int b;
/* Widened alignment lifts the segment's p_align to 32, so linked code
 * reads this variable at TP + 32 + st_value: a library that places the
 * image at TP + 16 loses the seed, and a thread pointer that is not
 * aligned to the gap puts the address off by 16. */
static __thread int wide __attribute__((aligned(32))) = 0x2a;

extern void *__gs_tcb_self(void);

#ifdef GS_TARGET_WINDOWS
/* Windows branch (Task 6): no ELF TLS image, no auxv and no syscall
 * surface - the __thread variables above are served by the emutls
 * provider (os/windows/emutls.c). What must hold is the same
 * user-visible contract: the initial values, the widened alignment, a
 * live __gs_tcb_self, and a per-thread errno - the worker's errno
 * address must differ from the main thread's, which is the two-thread
 * emutls proof the plan's review focus asks for. */
/* The main thread's identity and errno slot, published before the
 * worker starts (single worker, no race). */
static void *main_self;
static int *main_errno;

static void *tls_worker(void *arg) {
    volatile int *wp = &wide;
    (void)arg;

    if (a != 42 || b != 0 || *wp != 0x2a || (uintptr_t)wp % 32 != 0) {
        return (void *)1;
    }
    if (!__gs_tcb_self() || __gs_tcb_self() == main_self) {
        return (void *)2;
    }
    if (__errno_location() == main_errno) {
        return (void *)3;
    }
    errno = 9;
    if (a != 42) {
        return (void *)4;
    }
    return 0;
}

int main(void) {
    volatile int *wp = &wide;
    pthread_t t;
    void *r = (void *)5;

    if (a != 42 || b != 0 || *wp != 0x2a || (uintptr_t)wp % 32 != 0) {
        return 1;
    }
    a = 7;
    b = 9;
    if (!__gs_tcb_self()) {
        return 2;
    }
    errno = 3;
    if (*__errno_location() != 3) {
        return 3;
    }
    main_self = __gs_tcb_self();
    main_errno = __errno_location();
    if (pthread_create(&t, 0, tls_worker, 0)) {
        return 6;
    }
    if (pthread_join(t, &r) || r != 0) {
        return 7;
    }
    if (write(1, "ok windows: tls\n", 16) != 16) {
        return 8;
    }
    return 0;
}

#else /* Linux: the full ELF TLS and auxv surface */

extern unsigned long *__gs_auxv;

/* AT_PAGESZ; the value 4096 is the pinned page size of this target. */
#define AT_PAGESZ 6

int main(void) {
    unsigned long *aux;
    int pagesz = 0;
    /* Through a volatile pointer on purpose: `&wide % 32` written
     * directly folds to a constant 0 by the declared alignment, and the
     * check would catch nothing. */
    volatile int *wp = &wide;

    if (a != 42 || b != 0) {
        return 1;
    }
    if (*wp != 0x2a || (uintptr_t)wp % 32 != 0) {
        return 9;
    }
    a = 7;
    b = 9;
    if (!__gs_tcb_self()) {
        return 2;
    }
    errno = 3;
    if (*__errno_location() != 3) {
        return 3;
    }
    if (write(-1, "x", 1) != -1 || errno != EBADF) {
        return 4;
    }
    if (syscall(9999, 0, 0, 0, 0, 0, 0) != -1 || errno != ENOSYS) {
        return 5;
    }
    if (write(1, "ok tls\n", 7) != 7 || errno != ENOSYS) {
        return 6;
    }
    /* Scan to AT_NULL instead of checking __gs_auxv[0]: on x86-64 Linux
     * AT_SYSINFO_EHDR (33) is commonly the first entry. */
    aux = __gs_auxv;
    if (!aux) {
        return 7;
    }
    while (aux[0] != 0) {
        if (aux[0] == AT_PAGESZ && aux[1] == 4096) {
            pagesz = 1;
        }
        aux += 2;
    }
    if (!pagesz) {
        return 8;
    }
    return 0;
}
#endif /* Linux branch */
