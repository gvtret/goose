/* _setjmp and _longjmp: save and restore the callee-saved registers and
 * the return point. Signal masks are not touched, as the runtime
 * expects, so slot 12 of the glibc/musl layout stays empty. The saved
 * x30 is the return point, so there is no rip slot as on x86-64, and
 * d8-d15 are callee-saved under AAPCS64: skipping them would let a
 * _longjmp corrupt the caller's live FP values. */

.section .text
.globl _setjmp
.type _setjmp, @function
_setjmp:
    stp x19, x20, [x0]
    stp x21, x22, [x0, #16]
    stp x23, x24, [x0, #32]
    stp x25, x26, [x0, #48]
    stp x27, x28, [x0, #64]
    stp x29, x30, [x0, #80]          /* slots 10 and 11 */
    mov x1, sp
    str x1, [x0, #104]               /* slot 13: slot 12 stays empty */
    stp d8, d9, [x0, #112]
    stp d10, d11, [x0, #128]
    stp d12, d13, [x0, #144]
    stp d14, d15, [x0, #160]
    mov w0, #0
    ret
.size _setjmp, . - _setjmp

.globl _longjmp
.type _longjmp, @function
_longjmp:
    ldp x19, x20, [x0]
    ldp x21, x22, [x0, #16]
    ldp x23, x24, [x0, #32]
    ldp x25, x26, [x0, #48]
    ldp x27, x28, [x0, #64]
    ldp x29, x30, [x0, #80]
    ldr x2, [x0, #104]               /* the saved sp, x1 still holds value */
    ldp d8, d9, [x0, #112]
    ldp d10, d11, [x0, #128]
    ldp d12, d13, [x0, #144]
    ldp d14, d15, [x0, #160]
    mov w0, w1
    cbnz w0, 1f
    mov w0, #1                        /* _longjmp(env, 0) returns 1 */
1:
    mov sp, x2                        /* nothing may touch SP after this */
    ret
.size _longjmp, . - _longjmp

.section .note.GNU-stack,"",@progbits
