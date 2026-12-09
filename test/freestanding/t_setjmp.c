#include <setjmp.h>
#include <stdio.h>
#include <string.h>

/*
 * setjmp/longjmp of the target: return values and the callee-saved
 * register set. The register markers use the t_signal pattern - a
 * register variable pins the value into the register itself, so
 * whatever the compiler keeps there across the _setjmp call must
 * survive _longjmp. Which registers are callee-saved is an ABI
 * property: SysV x86-64 saves rbx/rbp/r12-r15 and xmm8-15, win64 adds
 * rdi/rsi and saves xmm6-15, AAPCS64 saves x19-x28 and d8-d15.
 */

static jmp_buf jb;

#if defined(GS_TARGET_WINDOWS)
/* win64 callee-saved set (design S8 3.1). */
static int callee_saved_roundtrip(void) {
    register long m_rbx __asm__("rbx");
    register long m_rdi __asm__("rdi");
    register long m_rsi __asm__("rsi");
    register long m_r12 __asm__("r12");
    register long m_r13 __asm__("r13");
    register long m_r14 __asm__("r14");
    register long m_r15 __asm__("r15");
    register double f6 __asm__("xmm6");
    register double f7 __asm__("xmm7");
    register double f8 __asm__("xmm8");
    register double f9 __asm__("xmm9");
    register double f10 __asm__("xmm10");
    register double f11 __asm__("xmm11");
    register double f12 __asm__("xmm12");
    register double f13 __asm__("xmm13");
    register double f14 __asm__("xmm14");
    register double f15 __asm__("xmm15");
    int jumped;

    m_rbx = 1; m_rdi = 3; m_rsi = 4;
    m_r12 = 12; m_r13 = 13; m_r14 = 14; m_r15 = 15;
    f6 = 6.5; f7 = 7.5; f8 = 8.5; f9 = 9.5; f10 = 10.5;
    f11 = 11.5; f12 = 12.5; f13 = 13.5; f14 = 14.5; f15 = 15.5;
    jumped = _setjmp(jb);
    if (jumped == 0) {
        /* Overwrite every marker the save captured, then jump back. */
        m_rbx = 101; m_rdi = 103; m_rsi = 104;
        m_r12 = 112; m_r13 = 113; m_r14 = 114; m_r15 = 115;
        f6 = 106.5; f7 = 107.5; f8 = 108.5; f9 = 109.5; f10 = 110.5;
        f11 = 111.5; f12 = 112.5; f13 = 113.5; f14 = 114.5; f15 = 115.5;
        _longjmp(jb, 1);
        return 1; /* unreachable: _longjmp does not return */
    }
    if (jumped != 1) return 2;
    if (m_rbx != 1 || m_rdi != 3 || m_rsi != 4) return 3;
    if (m_r12 != 12 || m_r13 != 13 || m_r14 != 14 || m_r15 != 15) return 4;
    if (f6 != 6.5 || f7 != 7.5 || f8 != 8.5 || f9 != 9.5) return 5;
    if (f10 != 10.5 || f11 != 11.5 || f12 != 12.5) return 6;
    if (f13 != 13.5 || f14 != 14.5 || f15 != 15.5) return 7;
    return 0;
}
#elif defined(__x86_64__)
/* SysV x86-64 GP callee-saved set: rbx, r12-r15 (rbp is not usable as a
 * register variable). The GP set is what arch/x86_64/setjmp.S saves -
 * the in-tree floor, the same pattern t_signal checks; the SysV
 * nonvolatile xmm8-15 are not part of our 8-slot jmp_buf, so they carry
 * no markers here. */
static int callee_saved_roundtrip(void) {
    register long m_rbx __asm__("rbx");
    register long m_r12 __asm__("r12");
    register long m_r13 __asm__("r13");
    register long m_r14 __asm__("r14");
    register long m_r15 __asm__("r15");
    int jumped;

    m_rbx = 1; m_r12 = 12; m_r13 = 13; m_r14 = 14; m_r15 = 15;
    jumped = _setjmp(jb);
    if (jumped == 0) {
        m_rbx = 101;
        m_r12 = 112; m_r13 = 113; m_r14 = 114; m_r15 = 115;
        _longjmp(jb, 1);
        return 1;
    }
    if (jumped != 1) return 2;
    if (m_rbx != 1) return 3;
    if (m_r12 != 12 || m_r13 != 13 || m_r14 != 14 || m_r15 != 15) return 4;
    return 0;
}
#elif defined(__aarch64__)
/* AAPCS64 callee-saved subset (t_signal checks the same pattern). */
static int callee_saved_roundtrip(void) {
    register long m20 __asm__("x20");
    register long m21 __asm__("x21");
    register long m22 __asm__("x22");
    register long m23 __asm__("x23");
    register double f8 __asm__("d8");
    register double f9 __asm__("d9");
    register double f10 __asm__("d10");
    register double f11 __asm__("d11");
    int jumped;

    m20 = 20; m21 = 21; m22 = 22; m23 = 23;
    f8 = 8.5; f9 = 9.5; f10 = 10.5; f11 = 11.5;
    jumped = _setjmp(jb);
    if (jumped == 0) {
        m20 = 120; m21 = 121; m22 = 122; m23 = 123;
        f8 = 108.5; f9 = 109.5; f10 = 110.5; f11 = 111.5;
        _longjmp(jb, 1);
        return 1;
    }
    if (jumped != 1) return 2;
    if (m20 != 20 || m21 != 21 || m22 != 22 || m23 != 23) return 3;
    if (f8 != 8.5 || f9 != 9.5 || f10 != 10.5 || f11 != 11.5) return 4;
    return 0;
}
#else
#error "libgs_c: unknown architecture for the setjmp fixture"
#endif

/* _longjmp must transfer into the setjmp frame from a nested call: the
 * stack pointer it restores belongs to the _setjmp point, not to the
 * caller that jumped. */
static jmp_buf nested_jb;

static void nested_throw(void) {
    _longjmp(nested_jb, 7);
}

int main(void) {
    int jumped = _setjmp(jb);
    if (jumped != 0) {
        /* A first-entry _setjmp returns 0; anything else here means the
         * implementation returned nonzero on the direct call. */
        return 1;
    }
    (void)jumped;

    static jmp_buf ret_jb;
    jumped = _setjmp(ret_jb);
    if (jumped == 0) {
        _longjmp(ret_jb, 9);
        return 2; /* unreachable: _longjmp does not return */
    }
    if (jumped != 9) {
        return 3;
    }

    /* longjmp(env, 0) must make _setjmp return 1, not 0. */
    static jmp_buf zero_jb;
    jumped = _setjmp(zero_jb);
    if (jumped == 0) {
        _longjmp(zero_jb, 0);
        return 4;
    }
    if (jumped != 1) {
        return 5;
    }

    /* The jump leaves a nested call: _setjmp's frame is two levels up. */
    jumped = _setjmp(nested_jb);
    if (jumped == 0) {
        nested_throw();
        return 6;
    }
    if (jumped != 7) {
        return 7;
    }

    int rc = callee_saved_roundtrip();
    if (rc) {
        return 10 + rc;
    }

    fputs("ok setjmp\n", stdout);
#if defined(GS_TARGET_WINDOWS)
    fputs("ok windows: setjmp\n", stdout);
#endif
    return 0;
}
