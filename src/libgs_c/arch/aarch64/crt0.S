/* Process entry point: unpack the initial stack and hand over to C.
 *
 * The kernel enters with SP pointing at argc, followed by argv[], a NULL
 * terminator, envp[], a NULL terminator and then the auxiliary vector.
 * __gs_start_c takes the same five arguments as on x86-64, in AAPCS64
 * registers x0..x4.
 */

.section .text
.globl _start
.type _start, @function
_start:
    mov x29, xzr                /* no caller: terminate the backchain */
    ldr x0, [sp]                /* argc */
    add x1, sp, #8              /* argv */
    add x2, x1, x0, lsl #3      /* argv[argc], the NULL after argv[] */
    add x2, x2, #8              /* envp, just past that NULL */
    mov x9, x2                  /* walk envp without losing it */
1:
    ldr x10, [x9], #8           /* the entry itself, then step past it */
    cbnz x10, 1b                /* no `pop` here: the walk is explicit */
    mov x3, sp                  /* initial stack top: the fourth argument */
    mov x4, x9                  /* auxv, past the NULL that ended envp */
    /* `and sp, sp, #-16` is not encodable: SP is not a valid source or
     * destination for a logical immediate, so it goes through a register. */
    mov x9, sp
    and x9, x9, #-16
    mov sp, x9                  /* 16-byte aligned at the call, per AAPCS64 */
    bl __gs_start_c
    brk #0                      /* __gs_start_c never returns (x86 has ud2) */
.size _start, . - _start

.section .note.GNU-stack,"",@progbits
