#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

/*
 * Worker threads: each copies the initial TLS image, runs work(), and
 * returns a value; join must wait for the TCB's ctid to clear and hand
 * back the result. Detached workers push their stack and TCB onto the
 * deferred list, which the test drains itself.
 *
 * Every worker also allocates and frees a mix of the four small classes
 * (16, 64, 256 and 1024 bytes) and ends with blocks still in its
 * per-thread allocator cache, so pthread_exit has to return them before
 * the TCB and TLS block are unmapped: a missing or late flush would either
 * leak the blocks or fault on the unmapped TLS. Blocks are also freed by a
 * different thread than the one that allocated them, in both directions,
 * and the main thread allocates the same classes again after a detached
 * worker's TCB has been drained.
 */

static __thread int mine;
/* Seeded in .tdata, so a worker that skips the image copy reads zero and
 * one that copies the parent's live block reads the parent's value. */
static __thread int seeded = 7;
/* The same proof at the segment's widened alignment: this program calls
 * malloc, and the allocator's 64-byte-aligned tcache lifts the TLS
 * segment's p_align to 64, so the linker reads this at
 * TP + max(p_align, 16) + st_value, well above TP + 16, and a worker
 * whose mapping placed the image at TP + 16, or whose thread pointer is
 * not the aligned mapping base, loses the seed. The offset is not
 * restated as a number because another aligned TLS object can raise
 * p_align again. The address is taken through a volatile pointer because
 * `&var % 32` folds to 0 by the declared alignment and would catch
 * nothing. */
static __thread int wide_seed __attribute__((aligned(32))) = 909;
static int done;
static int alloc_failures;

#define WORK_CLASSES 4
#define WORK_BLOCKS 32
#define CACHE_BATCH 8

static const size_t work_sizes[WORK_CLASSES] = {16, 64, 256, 1024};

/*
 * Allocate WORK_BLOCKS blocks of each class, write every requested byte,
 * then free them in the reverse class and block order. The last round
 * allocates and frees CACHE_BATCH blocks per class and leaves them in the
 * per-thread cache: with a cache of eight slots a thread that ends a cycle
 * of eight pushes always holds blocks at exit, so the exit hook has work
 * to do. Returns 1 on a NULL or misaligned block.
 */
static int churn(void) {
    void *block[WORK_CLASSES][WORK_BLOCKS];

    for (int c = 0; c < WORK_CLASSES; c++) {
        for (int i = 0; i < WORK_BLOCKS; i++) {
            unsigned char *p = malloc(work_sizes[c]);
            if (!p || ((uintptr_t)p & 15u)) {
                return 1;
            }
            for (size_t k = 0; k < work_sizes[c]; k++) {
                p[k] = (unsigned char)(c * 64 + i);
            }
            block[c][i] = p;
        }
    }
    for (int c = WORK_CLASSES - 1; c >= 0; c--) {
        for (int i = WORK_BLOCKS - 1; i >= 0; i--) {
            free(block[c][i]);
        }
    }
    for (int c = 0; c < WORK_CLASSES; c++) {
        for (int i = 0; i < CACHE_BATCH; i++) {
            block[c][i] = malloc(work_sizes[c]);
            if (!block[c][i] || ((uintptr_t)block[c][i] & 15u)) {
                return 1;
            }
        }
        for (int i = 0; i < CACHE_BATCH; i++) {
            free(block[c][i]);
        }
    }
    return 0;
}

static void *work(void *arg) {
    volatile int *wp = &wide_seed;

    mine = (int)(long)arg;
    if (*wp != 909 || (uintptr_t)wp % 32 != 0) {
        return (void *)(long)-9;
    }
    if (churn()) {
        return (void *)(long)-8;
    }
    return (void *)(long)(mine * 2 + seeded);
}

static void *detached_work(void *arg) {
    (void)arg;
    if (churn()) {
        __atomic_add_fetch(&alloc_failures, 1, __ATOMIC_SEQ_CST);
    }
    __atomic_fetch_add(&done, 1, __ATOMIC_SEQ_CST);
    return 0;
}

#ifdef GS_TARGET_WINDOWS
static void *detached_work(void *arg);
static volatile int stress_started;
static void *stress_exit_work(void *arg) {
    (void)arg;
    __atomic_fetch_add(&stress_started, 1, __ATOMIC_SEQ_CST);
    pthread_exit(0);
    return 0;
}
static void *stress_creator_work(void *arg) {
    (void)arg;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    for (int i = 0; i < 128; i++) {
        pthread_t t;
        if (pthread_create(&t, &attr,
                           (i & 1) ? stress_exit_work : detached_work, 0)) {
            pthread_attr_destroy(&attr);
            return (void *)(long)1;
        }
    }
    pthread_attr_destroy(&attr);
    return 0;
}
static void exit_handler(void) {
    write(1, "ok windows: pthread exit\n", 25);
}
static void *exit_sleeper(void *arg) {
    (void)arg;
    struct timespec d = {0, 300000000L};
    nanosleep(&d, 0);
    return 0;
}
#endif
static void *free_from_main_work(void *arg) {
    void **p = arg;

    for (int c = 0; c < WORK_CLASSES; c++) {
        free(p[c]);
    }
    return 0;
}

/* A block allocated in a worker and handed back for the main thread to
 * free; the pattern proves the bytes survived the handoff. */
static void *alloc_for_main_work(void *arg) {
    (void)arg;
    unsigned char *p = malloc(1024);

    if (!p || ((uintptr_t)p & 15u)) {
        return (void *)(long)-1;
    }
    for (size_t i = 0; i < 1024; i++) {
        p[i] = (unsigned char)(i * 7u);
    }
    return p;
}

int main(void) {
    pthread_t t[32];
    void *hand[WORK_CLASSES];
    void *got = 0;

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
        if (pthread_join(t[i], &r))
            return 2;
        if ((long)r == -8)
            return 8;
        if ((long)r != i * 2 + 7)
            return 2;
    }

    /* Cross-thread free, main to worker. */
    for (int c = 0; c < WORK_CLASSES; c++) {
        hand[c] = malloc(work_sizes[c]);
        if (!hand[c] || ((uintptr_t)hand[c] & 15u))
            return 6;
    }
    if (pthread_create(&t[0], 0, free_from_main_work, hand) ||
        pthread_join(t[0], &got) || (long)got != 0)
        return 6;

    /* Cross-thread free, worker to main. */
    if (pthread_create(&t[0], 0, alloc_for_main_work, 0) ||
        pthread_join(t[0], &got))
        return 7;
    if (!got || (long)got == -1 || ((uintptr_t)got & 15u))
        return 7;
    for (size_t i = 0; i < 1024; i++) {
        if (((unsigned char *)got)[i] != (unsigned char)(i * 7u))
            return 7;
    }
    free(got);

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
#ifdef GS_TARGET_WINDOWS
    /* No deferred list on this target: the OS owns a worker's stack,
     * and the record is freed by the detached exit itself. Waiting for
     * the last body proves every worker finished its churn. */
    for (int spins = 0; done < 32 && spins < 200000; spins++)
        sched_yield();
    if (done < 32)
        return 4;
#else
    for (int spins = 0; __gs_deferred_total() < 32 && spins < 200000;
         spins++)
        sched_yield();
    if (__gs_deferred_total() < 32)
        return 4;
    __gs_deferred_drain();
    if (__gs_deferred_count() != 0)
        return 5;
#endif
    pthread_attr_destroy(&da);
    if (alloc_failures != 0)
        return 9;

    /* Every detached worker left its caches full and exited; the exit hook
     * returned them before the TCB and TLS block were drained, so the main
     * thread can allocate the same classes again. The addresses are not
     * asserted: a lost block is not observable without allocator
     * introspection, which the library does not expose. */
    for (int c = 0; c < WORK_CLASSES; c++) {
        void *p[CACHE_BATCH + 1];
        for (int i = 0; i <= CACHE_BATCH; i++) {
            p[i] = malloc(work_sizes[c]);
            if (!p[i] || ((uintptr_t)p[i] & 15u))
                return 10;
            ((unsigned char *)p[i])[work_sizes[c] - 1] = 'r';
            if (((unsigned char *)p[i])[work_sizes[c] - 1] != 'r')
                return 10;
        }
        for (int i = 0; i <= CACHE_BATCH; i++) {
            free(p[i]);
        }
    }

    write(1, "ok thread\n", 10);
#ifdef GS_TARGET_WINDOWS
    /* The detached-record race: a detached worker whose start function
       ends immediately frees its record while the creator may not have
       run past CreateThread yet (pre-fix the parent read the freed
       record to decide who closes the handle). Half the workers end
       with pthread_exit, half with a plain return, so both exit paths
       are exercised; the test just has to survive them all. */
    pthread_t cr[4];
    for (int i = 0; i < 4; i++) {
        if (pthread_create(&cr[i], 0, stress_creator_work, 0)) return 11;
    }
    for (int i = 0; i < 4; i++) {
        void *r = 0;
        if (pthread_join(cr[i], &r) || r) return 12;
    }
    for (int spins = 0; stress_started < 256 && spins < 200000; spins++)
        sched_yield();
    if (stress_started < 256) return 13;
    for (int spins = 0; done < 32 + 256 && spins < 200000; spins++)
        sched_yield();
    if (done < 32 + 256) return 14;

    /* POSIX: the main thread's pthread_exit leaves the process alive
       while a worker runs; when the last thread ends, the process exits
       as if exit(0) had run - the atexit handler prints its line and
       the buffered printf must be flushed. */
    printf("ok windows: exit-flush");
    atexit(exit_handler);
    pthread_attr_t ea;
    pthread_attr_init(&ea);
    pthread_attr_setdetachstate(&ea, PTHREAD_CREATE_DETACHED);
    pthread_t et;
    if (pthread_create(&et, &ea, exit_sleeper, 0)) return 14;
    pthread_exit(0);
#endif
    return 0;
}
