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

int main(void) {
    stack_t old;
    if (sigaltstack(0, &old) || !(old.ss_flags & SS_DISABLE)) {
        return 1;
    }
    stack_t ss = {alt, 0, sizeof alt};
    if (sigaltstack(&ss, 0)) {
        return 2;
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

    write(1, "ok signal\n", 10);
    return 0;
}
