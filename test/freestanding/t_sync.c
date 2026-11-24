#include <pthread.h>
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
    write(1, "ok sync\n", 8);
    return 0;
}
