/* Process entry point: a stub until the aarch64 port tasks arrive.
 *
 * Stage 1 only needs an object whose e_machine is AArch64 so that the
 * target's crt0.o sits beside the cross-built archive. The real startup,
 * unpacking argc, argv, envp and auxv and calling __gs_start_c, comes
 * with the task that ports the syscall layer; until then _start is the
 * only label, and reaching it traps.
 */

.section .text
.globl _start
.type _start, @function
_start:
    brk #0xf000                 /* __gs_start_c is not linked yet */
.size _start, . - _start

.section .note.GNU-stack,"",@progbits
