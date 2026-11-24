#include <pthread.h>
#include <stddef.h>
#include <unistd.h>

/* pthread_getattr_np must describe the stack a thread really runs on:
 * the main thread's top comes from crt0 and its size from RLIMIT_STACK,
 * while a worker's bounds are the mmap block pthread_create made. The
 * runtime asks for both, so neither may be missing. */

static pthread_mutex_t gate = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t open = PTHREAD_COND_INITIALIZER;
static int go;

static void *waiter(void *arg) {
    (void)arg;
    pthread_mutex_lock(&gate);
    go = 1;
    pthread_cond_signal(&open);
    pthread_mutex_unlock(&gate);
    return 0;
}

int main(void) {
    pthread_attr_t a;
    void *lo = 0;
    size_t size = 0;

    if (pthread_getattr_np(pthread_self(), &a)) return 1;
    if (pthread_attr_getstack(&a, &lo, &size)) return 2;
    if (!lo || size < 4096) return 3;
    pthread_attr_destroy(&a);
    /* The runtime also calls pthread_getattr_np for worker threads, so
     * the worker's stack bounds must be filled in as well. */
    pthread_t w;
    if (pthread_create(&w, 0, waiter, 0)) return 4;
    pthread_mutex_lock(&gate);
    while (!go) pthread_cond_wait(&open, &gate);
    pthread_mutex_unlock(&gate);
    if (pthread_getattr_np(w, &a)) return 5;
    lo = 0; size = 0;
    if (pthread_attr_getstack(&a, &lo, &size)) return 6;
    if (!lo || size < 4096) return 7;
    pthread_attr_destroy(&a);
    if (pthread_join(w, 0)) return 8;
    write(1, "ok stackattr\n", 13);
    return 0;
}
