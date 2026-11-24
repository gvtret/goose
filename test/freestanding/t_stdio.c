#include <stdio.h>

int main(void) {
    FILE *f = fopen("t_stdio.tmp", "w");
    if (!f) {
        return 1;
    }
    if (fputs("line\n", f) == EOF || fputc('x', f) != 'x') {
        return 2;
    }
    if (fclose(f) != 0) {
        return 3;
    }

    f = fopen("t_stdio.tmp", "r");
    char b[16];
    if (fread(b, 1, 6, f) != 6 || b[0] != 'l') {
        return 4;
    }
    if (ferror(f)) {
        return 5;
    }
    fclose(f);

    FILE *o = fopen("t_stdio.tmp2", "w");
    if (!o) {
        return 6;
    }
    if (setvbuf(o, 0, _IONBF, 0)) {
        return 7;
    }
    flockfile(o);
    if (fwrite("zz", 1, 2, o) != 2) {
        funlockfile(o);
        return 8;
    }
    funlockfile(o);
    fclose(o);

    FILE *w = fopen("t_stdio.tmp3", "wb");
    if (!w) {
        return 9;
    }
    if (fwrite("bin", 1, 3, w) != 3) {
        return 10;
    }
    fclose(w);

    FILE *r = fopen("t_stdio.tmp3", "rb");
    if (!r) {
        return 11;
    }
    char bb[4] = {0};
    if (fread(bb, 1, 3, r) != 3 || bb[0] != 'b') {
        return 12;
    }
    fclose(r);

    FILE *a = fopen("t_stdio.tmp3", "ab");
    if (!a) {
        return 13;
    }
    if (fwrite("!", 1, 1, a) != 1) {
        return 14;
    }
    fclose(a);

    fputs("ok stdio\n", stdout);
    return 0;
}
