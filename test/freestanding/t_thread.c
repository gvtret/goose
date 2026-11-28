#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <unistd.h>

/* Worker threads: each copies the initial TLS image, runs work(), and
 * returns a value; join must wait for the TCB's ctid to clear and hand
 * back the result. Detached workers push their stack and TCB onto the
 * deferred list, which the test drains itself. */

static __thread int mine;
/* Seeded in .tdata, so a worker that skips the image copy reads zero and
 * one that copies the parent's live block reads the parent's value. */
static __thread int seeded = 7;
/* The same proof at the segment's widened alignment: the linker reads
 * this at TP + 32 + st_value (R = max(p_align, 16) with p_align 32), so
 * a worker whose mapping placed the image at TP + 16, or whose thread
 * pointer is not the aligned mapping base, loses the seed. The address
 * is taken through a volatile pointer because `&var % 32` folds to 0 by
 * the declared alignment and would catch nothing. */
static __thread int wide_seed __attribute__((aligned(32))) = 909;
static int done;

static void *work(void *arg) {
    volatile int *wp = &wide_seed;

    mine = (int)(long)arg;
    if (*wp != 909 || (uintptr_t)wp % 32 != 0) {
        return (void *)(long)-9;
    }
    return (void *)(long)(mine * 2 + seeded);
}

static void *detached_work(void *arg) {
    (void)arg;
    __atomic_fetch_add(&done, 1, __ATOMIC_SEQ_CST);
    return 0;
}

int main(void) {
    pthread_t t[32];
    /* The workers must read the initial image, not this thread's live
     * block: change our copy before they start so a copy of the live
     * block would answer 100 instead of 7. */
    seeded = 100;
    wide_seed = 1010;
    for (long i = 0; i < 8; i++)
        if (pthread_create(&t[i], 0, work, (void *)i))
            return 1;
    for (long i = 0; i < 8; i++) {
        void *r = 0;
        if (pthread_join(t[i], &r) || (long)r != i * 2 + 7)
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
