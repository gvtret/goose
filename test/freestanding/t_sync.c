#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>
static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t c = PTHREAD_COND_INITIALIZER;
static int counter, ready;
static void *bump(void *arg) {
    (void)arg;
    pthread_mutex_lock(&m);
    counter++;
    ready = 1;
    pthread_cond_signal(&c);
    pthread_mutex_unlock(&m);
    return 0;
}
int main(void) {
    pthread_t t;
    if (pthread_create(&t, 0, bump, 0)) return 1;
    pthread_mutex_lock(&m);
    while (!ready) pthread_cond_wait(&c, &m);
    pthread_mutex_unlock(&m);
    pthread_join(t, 0);
    if (counter != 1) return 2;
    /* A separate condvar with an explicitly chosen clock: an
       implementation that defaults to REALTIME and reads a monotonic
       deadline expires immediately, and the test would pass with the
       wrong semantics. */
    pthread_cond_t mc;
    pthread_condattr_t ca;
    if (pthread_condattr_init(&ca)) return 3;
    if (pthread_condattr_setclock(&ca, CLOCK_MONOTONIC)) return 4;
    if (pthread_cond_init(&mc, &ca)) return 5;
    pthread_condattr_destroy(&ca);
    struct timespec t0, ts;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    ts = t0;
    ts.tv_nsec += 10000000;
    if (ts.tv_nsec >= 1000000000) { ts.tv_sec++; ts.tv_nsec -= 1000000000; }
    pthread_mutex_lock(&m);
    int rc = pthread_cond_timedwait(&mc, &m, &ts);
    struct timespec t1;
    clock_gettime(CLOCK_MONOTONIC, &t1);
    pthread_mutex_unlock(&m);
    if (rc != 110) return 6;
    long waited = (t1.tv_sec - t0.tv_sec) * 1000000000L + (t1.tv_nsec - t0.tv_nsec);
    if (waited < 5000000L || waited > 1000000000L) return 7;
    /* An out-of-range deadline must be rejected with EINVAL, not retried
       in a loop of failing futex calls while the mutex is released. */
    struct timespec bad;
    clock_gettime(CLOCK_MONOTONIC, &bad);
    bad.tv_nsec = 2000000000;
    pthread_mutex_lock(&m);
    if (pthread_cond_timedwait(&mc, &m, &bad) != 22) return 8;
    pthread_mutex_unlock(&m);
    pthread_cond_destroy(&mc);
#ifdef GS_TARGET_WINDOWS
    /* The unnamed semaphore (SRW + CV): post/wait cycles must keep
       the counter readable after the wakes - a pre-fix tag shared the
       cv slot with the kernel, so the very first sem_post flipped the
       object into the named branch and every later call failed with
       EINVAL. */
    sem_t s;
    if (sem_init(&s, 0, 0)) return 9;
    for (int i = 1; i <= 3; i++) {
        if (sem_post(&s)) return 10;
        int v = -1;
        if (sem_getvalue(&s, &v)) return 11;
        if (v != i) return 12;
    }
    if (sem_trywait(&s)) return 13;
    if (sem_wait(&s) || sem_wait(&s)) return 14;
    if (sem_trywait(&s) == 0 || errno != EAGAIN) return 15;
    if (sem_destroy(&s)) return 16;
    /* A named semaphore: the plain reopen finds the same object (a
       pre-fix wide name had no NUL terminator, so every open built a
       fresh kernel object), O_EXCL reports EEXIST, and one permit
       crosses the two descriptors. getvalue stays the documented
       deviation (-1/EINVAL), and the object is gone after the last
       close, as the second documented deviation says. */
    sem_t *a = sem_open("/gs-tsync-1", O_CREAT, 0644, 0);
    if (a == SEM_FAILED) return 17;
    sem_t *b = sem_open("/gs-tsync-1", 0);
    if (b == SEM_FAILED) return 18;
    if (sem_open("/gs-tsync-1", O_CREAT | O_EXCL, 0644, 0) != SEM_FAILED ||
        errno != EEXIST)
        return 19;
    int v = 0;
    if (sem_getvalue(a, &v) != -1 || errno != EINVAL) return 20;
    if (sem_post(a)) return 21;
    if (sem_trywait(b)) return 22;
    if (sem_trywait(b) == 0 || errno != EAGAIN) return 23;
    if (sem_close(a) || sem_close(b)) return 24;
    if (sem_unlink("/gs-tsync-1")) return 25;
    if (sem_open("/gs-tsync-1", 0) != SEM_FAILED || errno != ENOENT)
        return 26;
    /* The POSIX default cond deadline runs on CLOCK_REALTIME: a
       pre-fix implementation timed it on the monotonic clock, so a
       portable realtime deadline expired on the spot. */
    pthread_cond_t rtc;
    if (pthread_cond_init(&rtc, 0)) return 27;
    pthread_condattr_t rca;
    if (pthread_condattr_init(&rca)) return 28;
    if (pthread_condattr_setclock(&rca, CLOCK_REALTIME)) return 29;
    pthread_condattr_destroy(&rca);
    struct timespec rs, re, tstart;
    if (clock_gettime(CLOCK_REALTIME, &tstart)) return 30;
    rs = tstart;
    rs.tv_nsec += 50000000;
    if (rs.tv_nsec >= 1000000000) { rs.tv_sec++; rs.tv_nsec -= 1000000000; }
    pthread_mutex_lock(&m);
    int rrc = pthread_cond_timedwait(&rtc, &m, &rs);
    if (clock_gettime(CLOCK_REALTIME, &re)) return 31;
    pthread_mutex_unlock(&m);
    if (rrc != 110) return 32;
    long rwaited = (re.tv_sec - tstart.tv_sec) * 1000000000L +
                   (re.tv_nsec - tstart.tv_nsec);
    if (rwaited < 0L || rwaited > 10000000000L) return 33;
    if (pthread_cond_destroy(&rtc)) return 34;
#endif
    write(1, "ok sync\n", 8);
    return 0;
}
