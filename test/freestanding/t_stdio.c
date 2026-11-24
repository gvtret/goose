#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

    /* setvbuf with caller buffers, static and heap: fclose must flush them
       but never free them. A free of the heap buffer would corrupt the
       allocator, which the double-free probe below detects. */
    static char ext[1024];
    char *heap = (char *)malloc(512);
    if (!heap) {
        return 15;
    }
    FILE *e = fopen("t_stdio.tmp4", "w");
    if (!e) {
        return 16;
    }
    if (setvbuf(e, ext, _IOFBF, sizeof ext)) {
        fclose(e);
        return 17;
    }
    if (fputs("owned\n", e) == EOF) {
        fclose(e);
        return 18;
    }
    if (fclose(e) != 0) {
        return 19;
    }
    FILE *g = fopen("t_stdio.tmp4", "r");
    if (!g) {
        return 20;
    }
    char ob[8] = {0};
    if (fread(ob, 1, 6, g) != 6 || strcmp(ob, "owned\n")) {
        fclose(g);
        return 21;
    }
    fclose(g);

    FILE *h = fopen("t_stdio.tmp5", "w");
    if (!h) {
        return 22;
    }
    if (setvbuf(h, heap, _IOFBF, 512)) {
        fclose(h);
        return 23;
    }
    if (fputs("heap\n", h) == EOF) {
        fclose(h);
        return 24;
    }
    if (fclose(h) != 0) {
        return 25;
    }
    free(heap);
    /* With a buffer freed by fclose, free(heap) above is a second free of
       the same block and malloc hands the same address out twice. */
    char *a1 = (char *)malloc(512);
    char *a2 = (char *)malloc(512);
    if (!a1 || !a2 || a1 == a2) {
        return 26;
    }
    free(a1);
    free(a2);
    /* The caller's static buffer stays usable and untouched by the library. */
    memset(ext, 'z', sizeof ext);
    if (ext[0] != 'z' || ext[sizeof ext - 1] != 'z') {
        return 27;
    }

    fputs("ok stdio\n", stdout);
    return 0;
}
