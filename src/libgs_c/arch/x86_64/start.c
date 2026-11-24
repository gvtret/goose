#include <stdlib.h>
#include <unistd.h>

/* The generated program keeps its own main; crt0 calls this C part. */
extern int main(int argc, char **argv);

char **environ;
unsigned long *__gs_auxv;

void __gs_start_c(int argc, char **argv, char **envp,
                  unsigned long stack_top, unsigned long *auxv) {
    /* stack_top becomes the main thread's TLS and stack bound (task 3). */
    (void)stack_top;
    environ = envp;
    __gs_auxv = auxv;
    exit(main(argc, argv));
}
