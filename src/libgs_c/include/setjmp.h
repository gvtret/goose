#ifndef GS_SETJMP_H
#define GS_SETJMP_H

/* The context slots, one long each; the order and width are the
 * glibc/musl jmp_buf of the target, asserted here and re-checked per
 * target by test/freestanding/abi_test.py. */
#if defined(GS_TARGET_WINDOWS)
/* win64 callee-saved set (design S8 3.1): rbx, rbp, rdi, rsi, r12-r15
 * in slots 0..7, rsp in 8, rip in 9 and xmm6-15 in 10..29 - two GP
 * registers more than SysV and the whole nonvolatile SIMD set. Each
 * xmm register is 128 bits and takes two slots (the buffer is only
 * 8-byte aligned, so the values travel as movdqu); arch/
 * x86_64_windows/setjmp.S owns the exact offsets. */
typedef long long jmp_buf[30];
_Static_assert(sizeof(jmp_buf) == 30 * 8, "jmp_buf must be 30 slots");
#elif defined(__x86_64__)
/* rbx, rbp, r12-r15, rsp, rip: eight 64-bit slots. */
typedef long jmp_buf[8];
_Static_assert(sizeof(jmp_buf) == 8 * 8, "jmp_buf must be 8 slots");
#elif defined(__aarch64__)
/* x19-x28 in slots 0..9, x29 and x30 in 10 and 11, slot 12 empty (the
 * place where a sigmask-taking setjmp would keep its mask), the stack
 * pointer in slot 13, and d8-d15 in 14..21: 21 values, 22 slots. The
 * return point is the saved x30, so there is no rip slot. */
typedef long jmp_buf[22];
_Static_assert(sizeof(jmp_buf) == 22 * 8, "jmp_buf must be 22 slots");
#else
#error "libgs_c: unknown architecture for jmp_buf"
#endif

int _setjmp(jmp_buf env);
void _longjmp(jmp_buf env, int value);

#define setjmp(env) _setjmp(env)
#define longjmp(env, value) _longjmp(env, value)

#endif
