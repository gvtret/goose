/* Buffered stdout must survive _Exit: the printf output stays in the
   stdio buffer and is never flushed, so stdout is empty. If _Exit
   returned (or flushed), main's return would emit the line. */
#include <stdio.h>
#include <stdlib.h>

int main(void) {
    printf("not flushed\n");
    _Exit(0);
    return 0;
}
