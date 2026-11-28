/* The single syscall instruction in libgs_c.
 *
 * long __gs_syscall6(long number, long a1, long a2, long a3,
 *                    long a4, long a5, long a6);
 *
 * The C caller speaks AAPCS64: the number arrives in x0 and a1..a6 in
 * x1..x6. The kernel wants the number in x8 and the arguments in x0..x5,
 * so the wrapper shifts everything down one register. Unlike the x86-64
 * version, the sixth argument is a register here, not a stack slot.
 *
 * The return contract is the x86 one: the kernel leaves its result (or
 * -errno, for a failure) in x0, which is already the C return value.
 */

.section .text
.globl __gs_syscall6
.type __gs_syscall6, @function
__gs_syscall6:
    mov x8, x0                  /* syscall number */
    mov x0, x1                  /* a1 */
    mov x1, x2                  /* a2 */
    mov x2, x3                  /* a3 */
    mov x3, x4                  /* a4 */
    mov x4, x5                  /* a5 */
    mov x5, x6                  /* a6 */
    svc #0
    ret                         /* x0: result or -errno */
.size __gs_syscall6, . - __gs_syscall6

.section .note.GNU-stack,"",@progbits
