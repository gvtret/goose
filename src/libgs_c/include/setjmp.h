#ifndef GS_SETJMP_H
#define GS_SETJMP_H

/* rbx, rbp, r12-r15, rsp, rip: eight 64-bit slots. */
typedef long jmp_buf[8];

int _setjmp(jmp_buf env);
void _longjmp(jmp_buf env, int value);

#define setjmp(env) _setjmp(env)
#define longjmp(env, value) _longjmp(env, value)

#endif
