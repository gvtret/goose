#include <setjmp.h>
#include <signal.h>
#include <unistd.h>

static volatile int hit;
static volatile int usr2_hits;
static volatile int nested;
static char alt[8192];

static void on_usr2(int sig) {
    (void)sig;
    usr2_hits++;
}

static void on_usr1(int sig) {
    (void)sig;
    char local = 0;
    hit = &local >= alt && &local < alt + sizeof alt ? 1 : 2;
    /* sa_mask holds SIGUSR2: raising it inside this handler must leave
     * it pending, not run on_usr2 nested. Only a mask written at the
     * kernel's offset 24 does that (at 16 the kernel ignores it and
     * delivers here; measured on qemu-aarch64 10.1, 2026-11-28). */
    raise(SIGUSR2);
    nested = usr2_hits ? 1 : 0;
}

/* The flags read back from the kernel must carry the caller's bits as
 * the target stores them. x86-64 forces SA_RESTORER for its rt_sigreturn
 * trampoline, and glibc never exposes it, so the library strips it there;
 * arm64 stores the flags verbatim, so a bit the caller set must survive
 * the round trip. Before the strip was made x86-only this returned 3 on
 * aarch64: the unconditional mask dropped the user's bit (measured with
 * qemu-aarch64 10.1, 2026-11-29). */
static int restorer_flag_roundtrip(void) {
    struct sigaction set;
    struct sigaction back;

    set = (struct sigaction){0};
    set.sa_handler = on_usr2;
    set.sa_flags = SA_RESTORER;
    sigemptyset(&set.sa_mask);
    if (sigaction(SIGUSR2, &set, 0)) {
        return 1;
    }
    back = (struct sigaction){0};
    if (sigaction(SIGUSR2, 0, &back)) {
        return 2;
    }
#if defined(__x86_64__)
    if (back.sa_flags & SA_RESTORER) {
        return 3;
    }
#elif defined(__aarch64__)
    if (!(back.sa_flags & SA_RESTORER)) {
        return 3;
    }
#else
#error "libgs_c tests: the restorer flag case has no rule for this arch"
#endif
    return 0;
}

#if defined(__aarch64__)
/* The AAPCS64 callee-saved registers a _longjmp must restore: x20-x23 and
 * d8-d15. Each marker is pinned to the register itself with a register
 * variable, so the value is in that register across the _setjmp call and
 * survives whatever spills the compiler makes at -O0 or -O2. Skipping any
 * of them would let _longjmp corrupt a caller's live value; this case is
 * the in-tree floor under arch/aarch64/setjmp.S. */
static jmp_buf regs;

static int callee_saved_roundtrip(void) {
    register long m20 __asm__("x20");
    register long m21 __asm__("x21");
    register long m22 __asm__("x22");
    register long m23 __asm__("x23");
    register double f8 __asm__("d8");
    register double f9 __asm__("d9");
    register double f10 __asm__("d10");
    register double f11 __asm__("d11");
    register double f12 __asm__("d12");
    register double f13 __asm__("d13");
    register double f14 __asm__("d14");
    register double f15 __asm__("d15");
    int jumped;

    m20 = 20;
    m21 = 21;
    m22 = 22;
    m23 = 23;
    f8 = 8.5;
    f9 = 9.5;
    f10 = 10.5;
    f11 = 11.5;
    f12 = 12.5;
    f13 = 13.5;
    f14 = 14.5;
    f15 = 15.5;
    jumped = _setjmp(regs);
    if (jumped == 0) {
        /* Overwrite every marker the save captured, then jump back. */
        m20 = 120;
        m21 = 121;
        m22 = 122;
        m23 = 123;
        f8 = 108.5;
        f9 = 109.5;
        f10 = 110.5;
        f11 = 111.5;
        f12 = 112.5;
        f13 = 113.5;
        f14 = 114.5;
        f15 = 115.5;
        _longjmp(regs, 1);
    }
    if (jumped != 1) {
        return 20;
    }
    if (m20 != 20) return 21;
    if (m21 != 21) return 22;
    if (m22 != 22) return 23;
    if (m23 != 23) return 24;
    if (f8 != 8.5) return 31;
    if (f9 != 9.5) return 32;
    if (f10 != 10.5) return 33;
    if (f11 != 11.5) return 34;
    if (f12 != 12.5) return 35;
    if (f13 != 13.5) return 36;
    if (f14 != 14.5) return 37;
    if (f15 != 15.5) return 38;
    return 0;
}
#endif

int main(void) {
    stack_t old;
    if (sigaltstack(0, &old) || !(old.ss_flags & SS_DISABLE)) {
        return 1;
    }
    stack_t ss = {alt, 0, sizeof alt};
    if (sigaltstack(&ss, 0)) {
        return 2;
    }

    /* The restorer-bit case first: it installs on_usr2 once itself and
     * the x86 check below re-installs it without the extra bit, so the
     * two orderings cannot hide each other's flags. */
    int rc = restorer_flag_roundtrip();
    if (rc) {
        return 10 + rc;
    }

    struct sigaction sa = {0};
    sa.sa_handler = on_usr2;
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGUSR2, &sa, 0)) {
        return 3;
    }

    sa = (struct sigaction){0};
    sa.sa_handler = on_usr1;
    sa.sa_flags = SA_ONSTACK;
    sa.sa_restorer = (void *)0xdead;
    sigemptyset(&sa.sa_mask);
    if (sigaddset(&sa.sa_mask, SIGUSR2)) {
        return 4;
    }
    if (sigaction(SIGUSR1, &sa, 0)) {
        return 5;
    }
    if (raise(SIGUSR1) || hit != 1) {
        return 6;
    }
    if (nested) {
        return 7;
    }
    /* The pending signal was not lost: sigreturn restored the mask and
     * the kernel delivered SIGUSR2 before returning to main. A raise
     * that had failed inside the handler lands here too (no hit). */
    if (usr2_hits != 1) {
        return 8;
    }

    /* _longjmp must return to the _setjmp point carrying its argument,
     * and must not return to its caller: the fall-through below is
     * only reachable if it does. */
    static jmp_buf jb;
    int jumped = _setjmp(jb);
    if (jumped == 0) {
        _longjmp(jb, 9);
        return 9;
    }
    if (jumped != 9) {
        return 10;
    }

#if defined(__aarch64__)
    /* The callee-saved and FP round trip through _setjmp/_longjmp. */
    rc = callee_saved_roundtrip();
    if (rc) {
        return rc;
    }
#endif

    write(1, "ok signal\n", 10);
    return 0;
}
