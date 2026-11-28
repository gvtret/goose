#ifndef GS_SETJMP_H
#define GS_SETJMP_H

/* The context slots, one long each; the order and width are the
 * glibc/musl jmp_buf of the target, asserted here and re-checked per
 * target by test/freestanding/abi_test.py. */
#if defined(__aarch64__)
/* x19-x28 in slots 0..9, x29 and x30 in 10 and 11, slot 12 empty (the
 * place where a sigmask-taking setjmp would keep its mask), the stack
 * pointer in slot 13, and d8-d15 in 14..21: 21 values, 22 slots. The
 * return point is the saved x30, so there is no rip slot. */
typedef long jmp_buf[22];
_Static_assert(sizeof(jmp_buf) == 22 * 8, "jmp_buf must be 22 slots");
#elif defined(__x86_64__)
/* rbx, rbp, r12-r15, rsp, rip: eight 64-bit slots. */
typedef long jmp_buf[8];
_Static_assert(sizeof(jmp_buf) == 8 * 8, "jmp_buf must be 8 slots");
#else
#error "libgs_c: unknown architecture for jmp_buf"
#endif

int _setjmp(jmp_buf env);
void _longjmp(jmp_buf env, int value);

#define setjmp(env) _setjmp(env)
#define longjmp(env, value) _longjmp(env, value)

#endif
