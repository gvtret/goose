#include <setjmp.h>
#include <signal.h>
#include <unistd.h>

static volatile int hit;
static char alt[8192];

static void on_usr1(int sig) {
    (void)sig;
    char local = 0;
    hit = &local >= alt && &local < alt + sizeof alt ? 1 : 2;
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
    sa.sa_handler = on_usr1;
    sa.sa_flags = SA_ONSTACK;
    sa.sa_restorer = (void *)0xdead;
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGUSR1, &sa, 0)) {
        return 3;
    }
    if (raise(SIGUSR1) || hit != 1) {
        return 4;
    }

    static jmp_buf jb;
    if (!_setjmp(jb)) {
        _longjmp(jb, 1);
    }

    write(1, "ok signal\n", 10);
    return 0;
}
