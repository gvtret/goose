#include <pthread.h>
#include <sched.h>
#include <unistd.h>

/* Worker threads: each copies the initial TLS image, runs work(), and
 * returns a value; join must wait for the TCB's ctid to clear and hand
 * back the result. Detached workers push their stack and TCB onto the
 * deferred list, which the test drains itself. */

static __thread int mine;
static int done;

static void *work(void *arg) {
    mine = (int)(long)arg;
    return (void *)(long)(mine * 2);
}

static void *detached_work(void *arg) {
    (void)arg;
    __atomic_fetch_add(&done, 1, __ATOMIC_SEQ_CST);
    return 0;
}

int main(void) {
    pthread_t t[32];
    for (long i = 0; i < 8; i++)
        if (pthread_create(&t[i], 0, work, (void *)i))
            return 1;
    for (long i = 0; i < 8; i++) {
        void *r = 0;
        if (pthread_join(t[i], &r) || (long)r != i * 2)
            return 2;
    }
    pthread_attr_t da;
    pthread_attr_init(&da);
    pthread_attr_setdetachstate(&da, PTHREAD_CREATE_DETACHED);
    for (int i = 0; i < 32; i++)
        if (pthread_create(&t[i], &da, detached_work, 0))
            return 3;
    /* done grows in the body, while the list record is added in
       pthread_exit, so wait for the cumulative number of pushes rather
       than for count: the last worker may not have pushed yet, which
       would make the test flaky. */
    for (int spins = 0; __gs_deferred_total() < 32 && spins < 200000;
         spins++)
        sched_yield();
    if (__gs_deferred_total() < 32)
        return 4;
    __gs_deferred_drain();
    if (__gs_deferred_count() != 0)
        return 5;
    pthread_attr_destroy(&da);
    write(1, "ok thread\n", 10);
    return 0;
}
