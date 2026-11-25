/* posix_selftest - one meaningful property check per covered symbol.
 *
 * Each check prints "ok <group>: <symbol>" on success and "FAIL ..." on
 * failure; check.py compares the set of ok-lines printed in chroot
 * against POSIX_SYMBOLS, so the line wording is part of the contract.
 * File operations run in the current directory: a private temp dir
 * outside chroot, an empty root inside it. No /proc, /dev or network.
 */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int failures;

static void check(const char *name, int condition) {
    if (condition) {
        printf("ok %s\n", name);
    } else {
        printf("FAIL %s\n", name);
        failures++;
    }
}

static void test_memory(void) {
    /* malloc: allocate, write both ends, read them back. */
    char *p = malloc(64);
    int ok = p != NULL;
    if (ok) {
        p[0] = 'a';
        p[63] = 'z';
        ok = p[0] == 'a' && p[63] == 'z';
    }
    free(p);
    check("memory: malloc", ok);

    /* calloc: everything zeroed. */
    unsigned *z = calloc(16, sizeof(unsigned));
    ok = z != NULL;
    if (ok) {
        for (int i = 0; i < 16 && ok; i++) {
            ok = z[i] == 0;
        }
    }
    free(z);
    check("memory: calloc", ok);

    /* realloc: grows and preserves the written prefix. */
    char *r = malloc(16);
    ok = r != NULL;
    if (ok) {
        memcpy(r, "0123456789abcde", 16);
        char *grown = realloc(r, 64);
        ok = grown != NULL &&
             memcmp(grown, "0123456789abcde", 16) == 0;
        free(grown ? grown : r);
    }
    check("memory: realloc", ok);

    /* free: the allocator stays usable for the next block. */
    char *f = malloc(32);
    ok = f != NULL;
    if (ok) {
        f[0] = 'x';
    }
    free(f);
    char *again = malloc(32);
    ok = ok && again != NULL;
    if (again) {
        again[0] = 'y';
    }
    free(again);
    check("memory: free", ok);

    char src[12] = "memcpy-test";
    char dst[12];
    memcpy(dst, src, sizeof src);
    check("memory: memcpy", strcmp(dst, "memcpy-test") == 0);

    /* memmove: overlapping shift forward keeps every byte. */
    char m[16] = "abcdef";
    memmove(m + 2, m, 7);
    check("memory: memmove",
          memcmp(m, "ababcdef", 8) == 0 && m[8] == '\0');

    char ms[8];
    memset(ms, 0xA5, sizeof ms);
    ok = 1;
    for (int i = 0; i < 8 && ok; i++) {
        ok = (unsigned char)ms[i] == 0xA5;
    }
    check("memory: memset", ok);

    check("memory: memcmp",
          memcmp("abc", "abc", 3) == 0 &&
          memcmp("abc", "abd", 3) < 0 &&
          memcmp("abd", "abc", 3) > 0);

    /* memchr: found at the right offset, absent returns NULL. */
    const char *hay = "hello world";
    const char *hit = memchr(hay, 'w', 11);
    check("memory: memchr",
          hit == hay + 6 && memchr(hay, 'x', 11) == NULL);
}

static void test_strings(void) {
    check("strings: strlen", strlen("abcdef") == 6 &&
          strlen("") == 0);

    check("strings: strcmp",
          strcmp("abc", "abc") == 0 &&
          strcmp("abc", "abd") < 0 &&
          strcmp("b", "a") > 0);

    check("strings: strncmp",
          strncmp("abcdef", "abcxyz", 3) == 0 &&
          strncmp("abcdef", "abcxyz", 4) < 0);

    char d[8];
    strcpy(d, "seven");
    check("strings: strcpy",
          strcmp(d, "seven") == 0 && d[5] == '\0');

    /* strncpy: bounded copy zero-pads when the source is shorter. */
    char nd[6];
    strncpy(nd, "ab", sizeof nd);
    check("strings: strncpy",
          nd[0] == 'a' && nd[1] == 'b' &&
          nd[2] == '\0' && nd[3] == '\0' && nd[5] == '\0');

    char cat[16] = "foo";
    check("strings: strcat",
          strcat(cat, "bar") == cat && strcmp(cat, "foobar") == 0);

    /* strchr: first occurrence; strrchr: last. */
    const char *s = "hello";
    check("strings: strchr",
          strchr(s, 'l') == s + 2 && strchr(s, 'z') == NULL);
    check("strings: strrchr",
          strrchr(s, 'l') == s + 3 && strrchr(s, 'z') == NULL);

    check("strings: strstr",
          strstr("hello world", "lo w") == "hello world" + 3 &&
          strstr("hello", "xyz") == NULL);

    char *cp = strdup("copy me");
    check("strings: strdup",
          cp != NULL && strcmp(cp, "copy me") == 0);
    free(cp);

    const char *msg = strerror(EINVAL);
    check("strings: strerror", msg != NULL && strlen(msg) > 0);
}

/* vsnprintf consumer: formats through a va_list like a log helper. */
static int fmt(char *buf, size_t size, const char *f, ...) {
    va_list ap;
    va_start(ap, f);
    int r = vsnprintf(buf, size, f, ap);
    va_end(ap);
    return r;
}

static void test_stdio(void) {
    /* Write phase: one stream exercises the output calls. */
    FILE *f = fopen("pst-io.tmp", "w");
    check("stdio: fopen", f != NULL);
    check("stdio: fputs", f != NULL && fputs("hello\n", f) >= 0);
    check("stdio: fputc", f != NULL && fputc('!', f) == '!');
    check("stdio: fprintf", f != NULL && fprintf(f, "%d", 42) == 2);
    check("stdio: fwrite", f != NULL && fwrite("AB", 1, 2, f) == 2);
    check("stdio: fflush", f != NULL && fflush(f) == 0);
    check("stdio: fclose", f != NULL && fclose(f) == 0);

    /* printf: the marker line must not start with "ok " (it would enter
     * the harness ok-line set); the count proves the rendered length. */
    check("stdio: printf",
          printf("stdio: printf via printf\n") == 25);

    /* Read phase over the same file: position tracking and EOF. */
    f = fopen("pst-io.tmp", "r");
    char buf[8];
    size_t got = f ? fread(buf, 1, 3, f) : 0;
    check("stdio: fread", got == 3 && memcmp(buf, "hel", 3) == 0);
    check("stdio: ferror", f != NULL && ferror(f) == 0);
    check("stdio: getc_unlocked", f != NULL && getc_unlocked(f) == 'l');
    /* flockfile/funlockfile are void: the observable property is that
     * I/O under the held lock works and the stream stays clean. */
    int locked = -1;
    if (f) {
        flockfile(f);
        locked = getc_unlocked(f);
        funlockfile(f);
    }
    check("stdio: flockfile", locked == 'o');
    check("stdio: funlockfile", f != NULL && ferror(f) == 0);
    if (f) {
        fclose(f);
    }

    /* fdopen: wraps a raw descriptor; fclose flushes and closes it. */
    int fd = open("pst-fdopen.tmp", O_CREAT | O_WRONLY | O_TRUNC, 0644);
    FILE *ff = fd < 0 ? NULL : fdopen(fd, "w");
    int wrote = ff ? fputs("fd", ff) : -1;
    int closed = ff ? fclose(ff) : -1;
    char rb[2] = {0, 0};
    FILE *rf = fopen("pst-fdopen.tmp", "r");
    size_t rn = rf ? fread(rb, 1, 2, rf) : 0;
    if (rf) {
        fclose(rf);
    }
    check("stdio: fdopen",
          ff != NULL && wrote >= 0 && closed == 0 &&
          rn == 2 && rb[0] == 'f' && rb[1] == 'd');

    /* setvbuf: an unbuffered stream writes through immediately. */
    FILE *sf = fopen("pst-vbuf.tmp", "w");
    int sv = sf ? setvbuf(sf, NULL, _IONBF, 0) : -1;
    int pc = sf ? fputc('Z', sf) : -1;
    int sc = sf ? fclose(sf) : -1;
    char vc = 0;
    FILE *sr = fopen("pst-vbuf.tmp", "r");
    size_t vn = sr ? fread(&vc, 1, 1, sr) : 0;
    if (sr) {
        fclose(sr);
    }
    check("stdio: setvbuf",
          sv == 0 && pc == 'Z' && sc == 0 && vn == 1 && vc == 'Z');

    char sb[32];
    int sn = snprintf(sb, sizeof sb, "%d/%s", 123, "ab");
    check("stdio: snprintf", sn == 6 && strcmp(sb, "123/ab") == 0);

    char vb[32];
    int vn2 = fmt(vb, sizeof vb, "%s=%d", "x", 7);
    check("stdio: vsnprintf", vn2 == 3 && strcmp(vb, "x=7") == 0);
}

static void cleanup(void) {
    /* The fixture owns every file it creates; leftovers would break the
     * next run in a reused working directory. */
    unlink("pst-io.tmp");
    unlink("pst-fdopen.tmp");
    unlink("pst-vbuf.tmp");
    unlink("pst-renamed.tmp");
    unlink("pst-unlink.tmp");
    unlink("pst.d/inner.tmp");
    rmdir("pst.d");
}

static void test_files(void) {
    int fd = open("pst-file.tmp", O_CREAT | O_RDWR | O_TRUNC, 0644);
    check("files: open", fd >= 0);

    ssize_t w = fd >= 0 ? write(fd, "abcdef", 6) : -1;
    check("files: write", w == 6);

    long pos = fd >= 0 ? (long)lseek(fd, 2, SEEK_SET) : -1;
    check("files: lseek", pos == 2);

    char rb[3];
    ssize_t r = fd >= 0 ? read(fd, rb, sizeof rb) : -1;
    check("files: read", r == 3 && memcmp(rb, "cde", 3) == 0);

    struct stat st;
    int fs = fd >= 0 ? fstat(fd, &st) : -1;
    check("files: fstat",
          fs == 0 && st.st_size == 6 && S_ISREG(st.st_mode));

    int ss = stat("pst-file.tmp", &st);
    check("files: stat",
          ss == 0 && st.st_size == 6 && S_ISREG(st.st_mode));

    /* No symlink yet (readlink joins in Task 10): lstat on a regular
     * file must report the file itself. */
    int ls = lstat("pst-file.tmp", &st);
    check("files: lstat",
          ls == 0 && st.st_size == 6 && S_ISREG(st.st_mode));

    /* fchmod: the mode lands and fstat observes it (umask-proof). */
    int fc = fd >= 0 ? fchmod(fd, 0640) : -1;
    int fs2 = fd >= 0 ? fstat(fd, &st) : -1;
    check("files: fchmod",
          fc == 0 && fs2 == 0 && (st.st_mode & 0777) == 0640);

    /* fcntl: set close-on-exec (numeric FD_CLOEXEC = 1) and read it
     * back; F_GETFD/F_SETFD need no vararg and no third argument. */
    int fr = fd >= 0 ? fcntl(fd, F_SETFD, 1) : -1;
    int fg = fd >= 0 ? fcntl(fd, F_GETFD) : -1;
    check("files: fcntl", fr == 0 && (fg & 1) == 1);

    int fy = fd >= 0 ? fsync(fd) : -1;
    check("files: fsync", fy == 0);

    /* close: succeeds once, then the descriptor is gone. */
    int cl = fd >= 0 ? close(fd) : -1;
    int cl2 = fd >= 0 ? close(fd) : -1;
    check("files: close", cl == 0 && cl2 == -1);

    /* rename: the old name disappears, the new one appears. */
    int rn = rename("pst-file.tmp", "pst-renamed.tmp");
    int gone = stat("pst-file.tmp", &st);
    int here = stat("pst-renamed.tmp", &st);
    check("files: rename",
          rn == 0 && gone == -1 && here == 0 && st.st_size == 6);

    /* unlink: removes the name for good. */
    int uf = open("pst-unlink.tmp", O_CREAT | O_WRONLY | O_TRUNC, 0644);
    if (uf >= 0) {
        close(uf);
    }
    int un = unlink("pst-unlink.tmp");
    int still = stat("pst-unlink.tmp", &st);
    check("files: unlink", uf >= 0 && un == 0 && still == -1);

    /* mkdir: creates the directory the openat/dirs groups then use. */
    int md = mkdir("pst.d", 0755);
    check("files: mkdir",
          (md == 0 || errno == EEXIST) &&
          stat("pst.d", &st) == 0 && S_ISDIR(st.st_mode));

    /* rmdir: only an empty directory goes away. */
    mkdir("pst-empty.d", 0755);
    int rm = rmdir("pst-empty.d");
    int gone2 = stat("pst-empty.d", &st);
    check("files: rmdir", rm == 0 && gone2 == -1);

    /* openat: opens relative to a real directory descriptor. */
    int dfd = open("pst.d", O_RDONLY | O_DIRECTORY);
    int fd2 = dfd >= 0 ? openat(dfd, "inner.tmp",
                                O_CREAT | O_WRONLY | O_TRUNC, 0644) : -1;
    ssize_t w2 = fd2 >= 0 ? write(fd2, "xy", 2) : -1;
    int c1 = dfd >= 0 ? close(dfd) : -1;
    int c2 = fd2 >= 0 ? close(fd2) : -1;
    check("files: openat",
          dfd >= 0 && fd2 >= 0 && w2 == 2 && c1 == 0 && c2 == 0);
}

static void test_dirs(void) {
    DIR *d = opendir("pst.d");
    check("dirs: opendir", d != NULL);

    int seen = 0;
    if (d) {
        struct dirent *e;
        while ((e = readdir(d)) != NULL) {
            if (strcmp(e->d_name, "inner.tmp") == 0) {
                seen = 1;
            }
        }
    }
    check("dirs: readdir", seen);

    check("dirs: closedir", d != NULL && closedir(d) == 0);
}

static int cmp_int(const void *a, const void *b) {
    int x = *(const int *)a;
    int y = *(const int *)b;
    return x < y ? -1 : (x > y ? 1 : 0);
}

static void test_qsort(void) {
    int v[9] = {8, 1, 7, 2, 6, 3, 5, 4, 0};
    qsort(v, 9, sizeof v[0], cmp_int);
    int sorted = 1;
    for (int i = 0; i < 9 && sorted; i++) {
        sorted = v[i] == i;
    }
    check("qsort: qsort", sorted);
}

int main(void) {
    test_memory();
    test_strings();
    test_stdio();
    test_files();
    test_dirs();
    test_qsort();
    cleanup();
    if (failures) {
        return 1;
    }
    printf("ok posix selftest\n");
    return 0;
}
