#ifndef GS_CORE_LOCK_H
#define GS_CORE_LOCK_H

/* A one-word spinlock for the core, which cannot depend on pthread. */
typedef struct gs_lock {
    unsigned int value;
} gs_lock;

static inline void gs_lock_acquire(gs_lock *lock) {
    while (__atomic_exchange_n(&lock->value, 1u, __ATOMIC_ACQUIRE)) {
        while (__atomic_load_n(&lock->value, __ATOMIC_RELAXED)) {
            /* The spin-wait hint of the target: x86 pauses; aarch64
             * has no `pause` mnemonic (its hint is `yield`), and the
             * assembler rejects the file otherwise, which would break
             * every includer. */
#if defined(__aarch64__)
            __asm__ __volatile__("yield");
#else
            __asm__ __volatile__("pause");
#endif
        }
    }
}

static inline void gs_lock_release(gs_lock *lock) {
    __atomic_store_n(&lock->value, 0u, __ATOMIC_RELEASE);
}

#endif
