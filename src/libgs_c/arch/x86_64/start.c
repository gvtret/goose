#include "../thread/tcb.h"
#include "internal.h"

#include <stdlib.h>
#include <unistd.h>

/* The generated program keeps its own main; crt0 calls this C part. */
extern int main(int argc, char **argv);

char **environ;
unsigned long *__gs_auxv;

void __gs_start_c(int argc, char **argv, char **envp,
                  unsigned long stack_top, unsigned long *auxv) {
    /* TLS comes first: errno and every later library call live in it. */
    __gs_tls_init(stack_top);
    environ = envp;
    __gs_auxv = auxv;
    exit(main(argc, argv));
}
