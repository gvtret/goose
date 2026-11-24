#ifndef GS_CORE_LOCK_H
#define GS_CORE_LOCK_H

/* A one-word spinlock for the core, which cannot depend on pthread. */
typedef struct gs_lock {
    unsigned int value;
} gs_lock;

static inline void gs_lock_acquire(gs_lock *lock) {
    while (__atomic_exchange_n(&lock->value, 1u, __ATOMIC_ACQUIRE)) {
        while (__atomic_load_n(&lock->value, __ATOMIC_RELAXED)) {
            __asm__ __volatile__("pause");
        }
    }
}

static inline void gs_lock_release(gs_lock *lock) {
    __atomic_store_n(&lock->value, 0u, __ATOMIC_RELEASE);
}

#endif
