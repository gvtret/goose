/* posix_selftest - one meaningful property check per covered symbol.
 *
 * Each check prints "ok <group>: <symbol>" on success and "FAIL ..." on
 * failure. check.py runs the fixture twice and compares the printed
 * ok-line set: the chroot run against POSIX_SYMBOLS_CHROOT, the
 * non-chroot run against the full POSIX_SYMBOLS - the line wording is
 * part of the contract. File operations run in the current directory: a
 * private temp dir outside chroot, an empty root inside it.
 */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <semaphore.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/resource.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

/*
 * The S7 headers above are included for their compile-time checks:
 * every kernel-layout static assert (sockaddr/msghdr, sockaddr_in{,6},
 * sockaddr_un, pollfd, fd_set, termios) is exercised here on both
 * targets, so a drifted layout fails the build before any test runs.
 * The structs are referenced lightly below for the same reason.
 */

/*
 * The numbers the wrappers and the kernel exchange verbatim must match
 * the kernel's exact values on this ABI.
 */
_Static_assert(EAGAIN == 11, "EAGAIN must match the Linux value");
_Static_assert(EINVAL == 22, "EINVAL must match the Linux value");
_Static_assert(SA_RESTORER == 0x04000000,
               "SA_RESTORER must match the kernel flag");

static char *selftest_argv0;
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

    /* calloc: everything zeroed, even when the allocator hands back a
     * block it just saw fully dirty. */
    unsigned *dirty = malloc(16 * sizeof(unsigned));
    if (dirty) {
        memset(dirty, 0xFF, 16 * sizeof(unsigned));
    }
    free(dirty);
    unsigned *z = calloc(16, sizeof(unsigned));
    ok = dirty != NULL && z != NULL;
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
    if (ff == NULL && fd >= 0) {
        /* fdopen failed and took no ownership: close the raw fd. */
        close(fd);
    }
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

    /* setvbuf: _IONBF writes through immediately, so the byte is on
     * disk before fclose; _IOFBF keeps it in the buffer, so the file
     * is still empty until fflush. Both probes read through a second,
     * raw descriptor while the writer stream is still open. */
    FILE *sf = fopen("pst-vbuf.tmp", "w");
    int sv = sf ? setvbuf(sf, NULL, _IONBF, 0) : -1;
    int pc = sf ? fputc('Z', sf) : -1;
    char early = 0;
    int efd = pc == 'Z' ? open("pst-vbuf.tmp", O_RDONLY) : -1;
    ssize_t ern = efd >= 0 ? read(efd, &early, 1) : -1;
    int eclose = efd >= 0 ? close(efd) : -1;
    int sc = sf ? fclose(sf) : -1;

    FILE *bf = fopen("pst-fbuf.tmp", "w");
    int bv = bf ? setvbuf(bf, NULL, _IOFBF, 0) : -1;
    int bpc = bf ? fputc('Z', bf) : -1;
    char hidden = 0;
    int hfd = bpc == 'Z' ? open("pst-fbuf.tmp", O_RDONLY) : -1;
    ssize_t hrn = hfd >= 0 ? read(hfd, &hidden, 1) : -1;
    int hclose = hfd >= 0 ? close(hfd) : -1;
    int hff = bf ? fflush(bf) : -1;
    char flushed = 0;
    int ffd = hff == 0 ? open("pst-fbuf.tmp", O_RDONLY) : -1;
    ssize_t frn = ffd >= 0 ? read(ffd, &flushed, 1) : -1;
    int fclose_fd = ffd >= 0 ? close(ffd) : -1;
    int bsc = bf ? fclose(bf) : -1;
    check("stdio: setvbuf",
          sv == 0 && pc == 'Z' && ern == 1 && early == 'Z' &&
          eclose == 0 && sc == 0 &&
          bv == 0 && bpc == 'Z' && hrn == 0 && hidden == 0 &&
          hclose == 0 && hff == 0 && frn == 1 && flushed == 'Z' &&
          fclose_fd == 0 && bsc == 0);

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
    unlink("pst-fbuf.tmp");
    unlink("pst-renamed.tmp");
    unlink("pst-unlink.tmp");
    unlink("pst-file.tmp");
    unlink("pst-sym.lnk");
    unlink("pst-sym.target");
    unlink("pst.d/inner.tmp");
    rmdir("pst.d");
    rmdir("pst-empty.d");
    unlink("pst-dup2.tmp");
    unlink("pst-dup2same.tmp");
    unlink("pst-popen-unknown.tmp");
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

    /* fchmod: windows is a no-op that validates the fd (design S8
     * 3.1) - the mode bits are not observable, so the check is the
     * return value and the type readback. */
#if defined(GS_TARGET_WINDOWS)
    int fc = fd >= 0 ? fchmod(fd, 0640) : -1;
    int fs2 = fd >= 0 ? fstat(fd, &st) : -1;
    check("files: fchmod", fc == 0 && fs2 == 0 && S_ISREG(st.st_mode));
#else
    /* fchmod: the mode lands and fstat observes it (umask-proof). */
    int fc = fd >= 0 ? fchmod(fd, 0640) : -1;
    int fs2 = fd >= 0 ? fstat(fd, &st) : -1;
    check("files: fchmod",
          fc == 0 && fs2 == 0 && (st.st_mode & 0777) == 0640);
#endif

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

    /* rmdir: only an empty directory goes away. The create keeps the
     * same 0 || EEXIST tolerance as above and additionally checks via
     * stat that the object really is a directory. */
    int md2 = mkdir("pst-empty.d", 0755);
    int empty_ok = (md2 == 0 || errno == EEXIST) &&
                   stat("pst-empty.d", &st) == 0 && S_ISDIR(st.st_mode);
    int rm = rmdir("pst-empty.d");
    int gone2 = stat("pst-empty.d", &st);
    check("files: rmdir", empty_ok && rm == 0 && gone2 == -1);

    /* openat: opens relative to a real directory descriptor. No dirfd
     * semantics on windows (design S8 3.1): the line is in the windows
     * excluded set and the whole probe stays out there. */
#if !defined(GS_TARGET_WINDOWS)
    int dfd = open("pst.d", O_RDONLY | O_DIRECTORY);
    int fd2 = dfd >= 0 ? openat(dfd, "inner.tmp",
                                O_CREAT | O_WRONLY | O_TRUNC, 0644) : -1;
    ssize_t w2 = fd2 >= 0 ? write(fd2, "xy", 2) : -1;
    int c1 = dfd >= 0 ? close(dfd) : -1;
    int c2 = fd2 >= 0 ? close(fd2) : -1;
    check("files: openat",
          dfd >= 0 && fd2 >= 0 && w2 == 2 && c1 == 0 && c2 == 0);
#endif /* not GS_TARGET_WINDOWS: openat has no dirfd semantics in S8 */

    /* symlink through the raw syscall (SYS_symlink = 88, always six
     * arguments), then readlink resolves the link to the target name.
     * aarch64 has no SYS_symlink: symlinkat with AT_FDCWD creates the
     * same link because every path used here is relative. */
    /* lstat describes the link itself (S_IFLNK); stat resolves it to
     * the regular target, a different inode. No symlinks exist on
     * windows in S8 (design S8 3.1): the symlink/readlink/lstat probe
     * is the excluded set's. */
#if !defined(GS_TARGET_WINDOWS)
    int tf = open("pst-sym.target", O_CREAT | O_WRONLY | O_TRUNC, 0644);
    int tc = tf >= 0 ? close(tf) : -1;
    #if defined(__aarch64__)
    int sl = tc == 0
        ? (int)syscall(SYS_symlinkat, (long)"pst-sym.target", (long)AT_FDCWD,
                       (long)"pst-sym.lnk", 0, 0, 0)
        : -1;
    #else
    int sl = tc == 0
        ? (int)syscall(SYS_symlink, (long)"pst-sym.target",
                       (long)"pst-sym.lnk", 0, 0, 0, 0)
        : -1;
    #endif
    char link_target[64];
    ssize_t rl = sl == 0
        ? readlink("pst-sym.lnk", link_target, sizeof link_target) : -1;
    check("files: readlink",
          sl == 0 && rl == (ssize_t)strlen("pst-sym.target") &&
          memcmp(link_target, "pst-sym.target", (size_t)rl) == 0);

    struct stat lst;
    int ls = lstat("pst-sym.lnk", &lst);
    int ts = ls == 0 ? stat("pst-sym.lnk", &st) : -1;
    check("files: lstat",
          ls == 0 && S_ISLNK(lst.st_mode) &&
          ts == 0 && S_ISREG(st.st_mode) &&
          st.st_ino != lst.st_ino);
#endif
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

/* ---- qsort: test helpers --------------------------------------------- */

/* Deterministic pseudo-random stream (a 32-bit LCG): the fixture needs no
 * entropy, and every target sorts exactly the same input. */
static unsigned int qs_next(unsigned int *state) {
    *state = *state * 1103515245u + 12345u;
    return (*state >> 16) & 0x7FFFu;
}

static int qs_is_sorted_int(const int *v, size_t n) {
    for (size_t i = 1; i < n; i++) {
        if (v[i - 1] > v[i]) {
            return 0;
        }
    }
    return 1;
}

/* Reordering may not change the multiset: sum and xor over the raw bits are
 * invariant, so comparing them before and after catches lost or duplicated
 * elements. */
static unsigned long qs_sum_int(const int *v, size_t n) {
    unsigned long sum = 0;
    for (size_t i = 0; i < n; i++) {
        sum += (unsigned long)(unsigned int)v[i];
    }
    return sum;
}

static unsigned int qs_xor_int(const int *v, size_t n) {
    unsigned int x = 0;
    for (size_t i = 0; i < n; i++) {
        x ^= (unsigned int)v[i];
    }
    return x;
}

/* Comparator that also validates its arguments: every pointer must lie
 * inside the array being sorted and sit on an element boundary. A partition
 * that steps out of its range would otherwise corrupt memory the test never
 * inspects. */
static unsigned long qs_probe_lo;
static size_t qs_probe_bytes;
static size_t qs_probe_size;
static int qs_probe_bad;

static int cmp_probe_int(const void *a, const void *b) {
    unsigned long oa = (unsigned long)a - qs_probe_lo;
    unsigned long ob = (unsigned long)b - qs_probe_lo;
    if (oa >= qs_probe_bytes || ob >= qs_probe_bytes ||
        oa % qs_probe_size != 0 || ob % qs_probe_size != 0) {
        qs_probe_bad = 1;
    }
    return cmp_int(a, b);
}

/* Counts comparisons so the duplicate-heavy cases can assert an upper bound:
   the three-way partition must not keep partitioning equal keys. */
static unsigned long qs_cmp_count;

static int cmp_count_int(const void *a, const void *b) {
    qs_cmp_count++;
    return cmp_int(a, b);
}

/* Element-size coverage: 1, 2, 4 and 8 byte integer keys. */
static int cmp_u8(const void *a, const void *b) {
    unsigned int x = *(const unsigned char *)a;
    unsigned int y = *(const unsigned char *)b;
    return x < y ? -1 : (x > y ? 1 : 0);
}

static int cmp_u16(const void *a, const void *b) {
    unsigned int x = *(const unsigned short *)a;
    unsigned int y = *(const unsigned short *)b;
    return x < y ? -1 : (x > y ? 1 : 0);
}

static int cmp_u32(const void *a, const void *b) {
    unsigned int x = *(const unsigned int *)a;
    unsigned int y = *(const unsigned int *)b;
    return x < y ? -1 : (x > y ? 1 : 0);
}

static int cmp_ulong(const void *a, const void *b) {
    unsigned long x = *(const unsigned long *)a;
    unsigned long y = *(const unsigned long *)b;
    return x < y ? -1 : (x > y ? 1 : 0);
}

/* 7-byte elements compared lexicographically over all bytes: a total order,
 * so the reference sort and qsort must produce identical bytes. */
static int cmp_bytes7(const void *a, const void *b) {
    const unsigned char *x = a;
    const unsigned char *y = b;
    for (size_t i = 0; i < 7; i++) {
        if (x[i] != y[i]) {
            return x[i] < y[i] ? -1 : 1;
        }
    }
    return 0;
}

/* 16- and 24-byte records: a key plus a payload. The order is a total order
 * on the record bytes, so a byte comparison against the reference is exact,
 * and a partial element move shows up as a payload mismatch. */
struct qs16 {
    unsigned int key;
    unsigned int tag[3];
};

struct qs24 {
    int key;
    char name[12];
    /* unsigned long long, not unsigned long: on LLP64 (windows) a long
     * is 32 bits and the record would shrink to 20 - the assert below
     * must hold on both ABIs. */
    unsigned long long value;
};

_Static_assert(sizeof(struct qs16) == 16, "qs16 must stay 16 bytes");
_Static_assert(sizeof(struct qs24) == 24, "qs24 must stay 24 bytes");

static int cmp_qs16(const void *a, const void *b) {
    const struct qs16 *x = a;
    const struct qs16 *y = b;
    if (x->key != y->key) {
        return x->key < y->key ? -1 : 1;
    }
    for (size_t i = 0; i < 3; i++) {
        if (x->tag[i] != y->tag[i]) {
            return x->tag[i] < y->tag[i] ? -1 : 1;
        }
    }
    return 0;
}

static int cmp_qs24(const void *a, const void *b) {
    const struct qs24 *x = a;
    const struct qs24 *y = b;
    if (x->key != y->key) {
        return x->key < y->key ? -1 : 1;
    }
    for (size_t i = 0; i < sizeof x->name; i++) {
        unsigned char cx = (unsigned char)x->name[i];
        unsigned char cy = (unsigned char)y->name[i];
        if (cx != cy) {
            return cx < cy ? -1 : 1;
        }
    }
    return x->value < y->value ? -1 : (x->value > y->value ? 1 : 0);
}

/* Independent insertion sort over the same byte elements: the oracle qsort
 * must reproduce byte for byte. `tmp` bounds the element size it supports. */
static void qs_reference_sort(char *base, size_t count, size_t size,
                              int (*cmp)(const void *, const void *)) {
    unsigned char tmp[32];
    for (size_t i = 1; i < count; i++) {
        char *item = base + i * size;
        for (size_t k = 0; k < size; k++) {
            tmp[k] = (unsigned char)item[k];
        }
        size_t j = i;
        while (j > 0 && cmp(base + (j - 1) * size, tmp) > 0) {
            char *dst = base + j * size;
            const char *src = base + (j - 1) * size;
            for (size_t k = 0; k < size; k++) {
                dst[k] = src[k];
            }
            j--;
        }
        char *dst = base + j * size;
        for (size_t k = 0; k < size; k++) {
            dst[k] = (char)tmp[k];
        }
    }
}

static int qs_is_sorted(const void *base, size_t count, size_t size,
                        int (*cmp)(const void *, const void *)) {
    const char *b = base;
    for (size_t i = 1; i < count; i++) {
        if (cmp(b + (i - 1) * size, b + i * size) > 0) {
            return 0;
        }
    }
    return 1;
}

/* One sized case: qsort a copy, sort another copy with the reference sort,
 * and demand ordered, byte-identical results. */
static int qs_check_sized_at(const void *src, size_t count, size_t size,
                             int (*cmp)(const void *, const void *),
                             size_t offset) {
    static unsigned char got[40 * 32];
    static unsigned char want[40 * 32];
    if (offset + count * size > sizeof got) {
        return 0;
    }
    const unsigned char *s = src;
    for (size_t i = 0; i < count * size; i++) {
        got[offset + i] = s[i];
        want[offset + i] = s[i];
    }
    qsort(got + offset, count, size, cmp);
    qs_reference_sort((char *)want + offset, count, size, cmp);
    return qs_is_sorted(got + offset, count, size, cmp) &&
           memcmp(got + offset, want + offset, count * size) == 0;
}

static int qs_check_sized(const void *src, size_t count, size_t size,
                          int (*cmp)(const void *, const void *)) {
    return qs_check_sized_at(src, count, size, cmp, 0);
}

static void test_qsort(void) {
    /* The historical case: nine distinct ints in a scrambled order. */
    int v[9] = {8, 1, 7, 2, 6, 3, 5, 4, 0};
    qsort(v, 9, sizeof v[0], cmp_int);
    int sorted = 1;
    for (int i = 0; i < 9 && sorted; i++) {
        sorted = v[i] == i;
    }

    /* 0, 1 and 2 elements: nothing to do, or exactly one swap in either
       direction. */
    int none[1] = {42};
    qsort(none, 0, sizeof none[0], cmp_int);
    int one[1] = {7};
    qsort(one, 1, sizeof one[0], cmp_int);
    int two[2] = {2, 1};
    qsort(two, 2, sizeof two[0], cmp_int);
    int two_sorted[2] = {1, 2};
    qsort(two_sorted, 2, sizeof two_sorted[0], cmp_int);
    sorted = sorted && none[0] == 42 && one[0] == 7 &&
             two[0] == 1 && two[1] == 2 &&
             two_sorted[0] == 1 && two_sorted[1] == 2;

    /* 1000 pseudo-random ints: ordered afterwards and a permutation of the
       input. The probe comparator fails the case if any comparison points
       outside the array or between elements. */
    static int rnd[1000];
    unsigned int state = 0xC0FFEEu;
    for (size_t i = 0; i < 1000; i++) {
        rnd[i] = (int)qs_next(&state);
    }
    unsigned long sum_before = qs_sum_int(rnd, 1000);
    unsigned int xor_before = qs_xor_int(rnd, 1000);
    qs_probe_lo = (unsigned long)rnd;
    qs_probe_bytes = sizeof rnd;
    qs_probe_size = sizeof rnd[0];
    qs_probe_bad = 0;
    qsort(rnd, 1000, sizeof rnd[0], cmp_probe_int);
    sorted = sorted && qs_is_sorted_int(rnd, 1000) &&
             qs_sum_int(rnd, 1000) == sum_before &&
             qs_xor_int(rnd, 1000) == xor_before && !qs_probe_bad;

    /* 1000 already sorted and 1000 reverse sorted ints: the inputs that made
       the old Lomuto partition quadratic. Every value must survive. */
    static int asc[1000];
    static int desc[1000];
    for (size_t i = 0; i < 1000; i++) {
        asc[i] = (int)i;
        desc[i] = (int)(999 - i);
    }
    qsort(asc, 1000, sizeof asc[0], cmp_int);
    qsort(desc, 1000, sizeof desc[0], cmp_int);
    int ramp = 1;
    for (size_t i = 0; i < 1000; i++) {
        ramp = ramp && asc[i] == (int)i && desc[i] == (int)i;
    }
    sorted = sorted && ramp;

    /* 1000-element bitonic organ pipe: median-of-three keeps choosing the
       peak, so the partition depth budget is spent and the remaining runs
       are finished by the heapsort fallback. A wrong sift_down fails here. */
    static int pipe[1000];
    for (size_t i = 0; i < 1000; i++) {
        pipe[i] = (int)(i < 500 ? i : 999 - i);
    }
    qsort(pipe, 1000, sizeof pipe[0], cmp_int);
    sorted = sorted && qs_is_sorted_int(pipe, 1000);

    /* 1000 equal keys: the three-way partition must not split them, and the
       equal run must be dropped without a second partition level. */
    static int flat[1000];
    for (size_t i = 0; i < 1000; i++) {
        flat[i] = 5;
    }
    qs_cmp_count = 0;
    qsort(flat, 1000, sizeof flat[0], cmp_count_int);
    for (size_t i = 0; i < 1000; i++) {
        sorted = sorted && flat[i] == 5;
    }
    sorted = sorted && qs_cmp_count < 4000;

    /* 1000 elements over 7 distinct keys: duplicate-heavy input must stay
       ordered and keep exactly those keys. */
    static int dup[1000];
    state = 0x5EEDu;
    for (size_t i = 0; i < 1000; i++) {
        dup[i] = (int)(qs_next(&state) % 7u) * 13;
    }
    sum_before = qs_sum_int(dup, 1000);
    xor_before = qs_xor_int(dup, 1000);
    qs_cmp_count = 0;
    qsort(dup, 1000, sizeof dup[0], cmp_count_int);
    unsigned int keys = 0;
    for (size_t i = 0; i < 1000; i++) {
        if (dup[i] >= 0 && dup[i] < 91 && dup[i] % 13 == 0) {
            keys |= 1u << (unsigned int)(dup[i] / 13);
        }
    }
    sorted = sorted && qs_is_sorted_int(dup, 1000) && keys == 0x7Fu &&
             qs_sum_int(dup, 1000) == sum_before &&
             qs_xor_int(dup, 1000) == xor_before &&
             qs_cmp_count < 8000;

    /* Element sizes 1, 2, 4 and 8: the value is its own key. */
    static unsigned char e1[37];
    static unsigned short e2[37];
    static unsigned int e4[37];
    static unsigned long e8[37];
    state = 0xBEEFu;
    for (size_t i = 0; i < 37; i++) {
        unsigned int r = qs_next(&state);
        e1[i] = (unsigned char)(r & 0xFFu);
        e2[i] = (unsigned short)(r * 3u);
        e4[i] = r * 2654435761u;
        e8[i] = (unsigned long)r * 0x9E3779B97F4A7C15ul;
    }
    sorted = sorted && qs_check_sized(e1, 37, sizeof e1[0], cmp_u8) &&
             qs_check_sized(e2, 37, sizeof e2[0], cmp_u16) &&
             qs_check_sized(e4, 37, sizeof e4[0], cmp_u32) &&
             qs_check_sized(e8, 37, sizeof e8[0], cmp_ulong);

    /* 16- and 24-byte records: whole elements have to move, not just the
       key. The static arrays are zeroed, so padding bytes are deterministic
       and the byte comparison is meaningful. */
    static struct qs16 e16[37];
    static struct qs24 e24[37];
    state = 0x1234u;
    for (size_t i = 0; i < 37; i++) {
        unsigned int r = qs_next(&state);
        e16[i].key = r;
        for (size_t k = 0; k < 3; k++) {
            e16[i].tag[k] = r * (unsigned int)(k + 1);
        }
        e24[i].key = (int)r;
        for (size_t k = 0; k < sizeof e24[i].name; k++) {
            e24[i].name[k] = (char)('a' + (int)((r + k) % 26u));
        }
        e24[i].value = (unsigned long)r * 7ul;
    }
    sorted = sorted && qs_check_sized(e16, 37, sizeof e16[0], cmp_qs16) &&
             qs_check_sized(e24, 37, sizeof e24[0], cmp_qs24);

    /* 7-byte elements starting at an odd address: odd sizes and unaligned
       element addresses must work without an alignment assumption. */
    static unsigned char odd[38 * 7];
    state = 0x77u;
    for (size_t i = 0; i < sizeof odd; i++) {
        odd[i] = (unsigned char)(qs_next(&state) & 0xFFu);
    }
    sorted = sorted && qs_check_sized_at(odd + 1, 37, 7, cmp_bytes7, 1);

    /* Degenerate calls return without touching memory: a null base with
       count 0, a zero element size and a missing comparator. */
    qsort(NULL, 0, sizeof(int), cmp_int);
    static int guard[4] = {4, 3, 2, 1};
    qsort(guard, 4, 0, cmp_int);
    qsort(guard, 4, sizeof guard[0], NULL);
    sorted = sorted && guard[0] == 4 && guard[1] == 3 &&
             guard[2] == 2 && guard[3] == 1;

    check("qsort: qsort", sorted);
}

static void test_time(void) {
    /* time: the epoch second is sane and the out parameter agrees with
     * the return value within the same call. */
    time_t now = 0;
    time_t r = time(&now);
    check("time: time", r > 0 && r == now);

    /* clock_gettime: CLOCK_MONOTONIC never goes backwards and the
     * nanosecond field stays inside one second. */
    struct timespec a, b;
    int ca = clock_gettime(CLOCK_MONOTONIC, &a);
    int cb = clock_gettime(CLOCK_MONOTONIC, &b);
    int nondecreasing = b.tv_sec > a.tv_sec ||
        (b.tv_sec == a.tv_sec && b.tv_nsec >= a.tv_nsec);
    check("time: clock_gettime",
          ca == 0 && cb == 0 && a.tv_nsec >= 0 &&
          a.tv_nsec < 1000000000L && nondecreasing);

    /* nanosleep: a 10 ms request really delays the monotonic clock. */
    struct timespec req = {0, 10000000L};
    struct timespec c, d;
    clock_gettime(CLOCK_MONOTONIC, &c);
    int ns = nanosleep(&req, 0);
    clock_gettime(CLOCK_MONOTONIC, &d);
    long ms = (d.tv_sec - c.tv_sec) * 1000L +
              (d.tv_nsec - c.tv_nsec) / 1000000L;
    check("time: nanosleep", ns == 0 && ms >= 10);
}

static void test_process(void) {
    /* getpid: positive and stable within one process. */
    pid_t pid = getpid();
    check("process: getpid", pid > 0 && getpid() == pid);

#if !defined(GS_TARGET_WINDOWS)
    /* getppid: the parent pid is real (the kernel reports 0 only for a
     * parent outside the PID namespace, which the chroot run creates),
     * never this process, and stable across calls. Windows has no
     * parent concept (design S8 3.1): the line is excluded there. */
    pid_t ppid = getppid();
    check("process: getppid",
          (ppid > 0 || pid == 1) && ppid != pid && getppid() == ppid);
#endif

    /* getenv: the harness plants GS_POSIX_MARKER in the run
     * environment, including the sudo fallback that resets it. */
    const char *marker = getenv("GS_POSIX_MARKER");
    check("process: getenv",
          marker != NULL && strcmp(marker, "gs-posix") == 0);

    /* environ: a non-NULL, NULL-terminated vector of strings holding
     * the same marker entry. */
    int seen_marker = 0;
    size_t count = 0;
    if (environ) {
        for (char **entry = environ; *entry; entry++) {
            count++;
            if (strncmp(*entry, "GS_POSIX_MARKER=", 16) == 0) {
                seen_marker = strcmp(*entry + 16, "gs-posix") == 0;
            }
        }
    }
    check("process: environ",
          environ != NULL && count > 0 && seen_marker);

    /* sysconf: page size and the online CPU count are positive. */
    check("process: sysconf",
          sysconf(_SC_PAGESIZE) > 0 &&
          sysconf(_SC_NPROCESSORS_ONLN) > 0);

    /* sched_yield: one yield reports success. */
    check("process: sched_yield", sched_yield() == 0);

    /* getentropy: fills the requested 16 bytes and they are not all
     * zero. No kernel32-only entropy source exists (design S8 4.3):
     * the line is in the windows excluded set. */
#if !defined(GS_TARGET_WINDOWS)
    unsigned char entropy[16] = {0};
    int ge = getentropy(entropy, sizeof entropy);
    int any = 0;
    for (size_t i = 0; i < sizeof entropy; i++) {
        any |= entropy[i] != 0;
    }
    check("process: getentropy", ge == 0 && any);
#endif

    /* getrlimit: the stack limit reads back positive; the unlimited
     * value (all ones) is positive too in unsigned arithmetic. Not in
     * S8 on windows: the line is excluded there. */
#if !defined(GS_TARGET_WINDOWS)
    struct rlimit limit;
    int gr = getrlimit(RLIMIT_STACK, &limit);
    check("process: getrlimit", gr == 0 && limit.rlim_cur > 0);
#endif

    /* srand: the same seed replays the same sequence. */
    srand(1234);
    int sequence[4];
    for (int i = 0; i < 4; i++) {
        sequence[i] = rand();
    }
    srand(1234);
    int replay = 1;
    for (int i = 0; i < 4 && replay; i++) {
        replay = rand() == sequence[i];
    }
    check("process: srand", replay);

    /* rand: different seeds diverge and values stay in range. */
    srand(1);
    int first_seed = rand();
    srand(2);
    int second_seed = rand();
    check("process: rand",
          first_seed != second_seed && first_seed >= 0 &&
          second_seed >= 0 && first_seed <= RAND_MAX &&
          second_seed <= RAND_MAX);

    /* fork/exec/wait and system/popen have no windows surface in S8
     * (design S8 3.5, the excluded set): the whole group from here to
     * popen stays Linux-only, and pipe gets a no-fork windows probe. */
#if !defined(GS_TARGET_WINDOWS)
    /* fork: child exits 0, parent waits and reads the status. */
    pid_t fp = fork();
    if (fp == 0) {
        _exit(0);
    }
    int fork_wait_ok = 0;
    if (fp > 0) {
        int wst = 0;
        pid_t wr = waitpid(fp, &wst, 0);
        fork_wait_ok = (wr == fp && WIFEXITED(wst) &&
                        WEXITSTATUS(wst) == 0);
    }
    check("process: fork wait", fork_wait_ok);

    /* fork: child exits 42, parent sees WEXITSTATUS 42. */
    pid_t fe = fork();
    if (fe == 0) {
        _exit(42);
    }
    int fork_exit_ok = 0;
    if (fe > 0) {
        int wst = 0;
        waitpid(fe, &wst, 0);
        fork_exit_ok = WIFEXITED(wst) && WEXITSTATUS(wst) == 42;
    }
    check("process: fork exit code", fork_exit_ok);

    /* exec self: re-exec this binary with --selftest-child. */
    pid_t es = fork();
    if (es == 0) {
        char *cargv[] = {selftest_argv0, "--selftest-child", NULL};
        execve(selftest_argv0, cargv, environ);
        _exit(127);
    }
    int exec_self_ok = 0;
    if (es > 0) {
        int wst = 0;
        waitpid(es, &wst, 0);
        exec_self_ok = WIFEXITED(wst) && WEXITSTATUS(wst) == 75;
    }
    check("process: exec self", exec_self_ok);

    /* execvp enoent: a missing name never execs; errno is ENOENT or
     * EACCES depending on the PATH components. */
    char *eargv[] = {"gs-missing-command-xyz", NULL};
    errno = 0;
    int eno_rc = execvp("gs-missing-command-xyz", eargv);
    int eno_ok = (eno_rc == -1 &&
                  (errno == ENOENT || errno == EACCES));
    check("process: execvp enoent", eno_ok);
#endif /* not GS_TARGET_WINDOWS: end of the fork/exec group */

    /* pipe: write and read across a fork. Windows has no fork in S8
     * (design S8 3.4): one process writes and reads, the writer still
     * open, which is the same pipe the fork variant exercises. */
#if defined(GS_TARGET_WINDOWS)
    int pfd[2];
    int pipe_ok = pipe(pfd) == 0;
    if (pipe_ok) {
        const char msg[] = "gs-pipe";
        ssize_t wn = write(pfd[1], msg, sizeof msg - 1);
        close(pfd[1]);
        char pbuf[16];
        ssize_t rn = read(pfd[0], pbuf, sizeof pbuf);
        close(pfd[0]);
        pipe_ok = wn == (ssize_t)(sizeof msg - 1) &&
                  rn == (ssize_t)(sizeof msg - 1) &&
                  memcmp(pbuf, "gs-pipe", sizeof msg - 1) == 0;
    }
    check("process: pipe", pipe_ok);
#else
    int pfd[2];
    int pipe_ok = pipe(pfd) == 0;
    if (pipe_ok) {
        pid_t pp = fork();
        if (pp == 0) {
            close(pfd[0]);
            const char msg[] = "gs-pipe";
            write(pfd[1], msg, sizeof msg - 1);
            close(pfd[1]);
            _exit(0);
        } else if (pp > 0) {
            close(pfd[1]);
            char buf[16];
            size_t total = 0;
            while (total < sizeof "gs-pipe") {
                ssize_t n = read(pfd[0], buf + total,
                                 sizeof buf - total);
                if (n <= 0) {
                    break;
                }
                total += (size_t)n;
            }
            close(pfd[0]);
            int wst = 0;
            waitpid(pp, &wst, 0);
            pipe_ok = pipe_ok &&
                      total == sizeof "gs-pipe" - 1 &&
                      memcmp(buf, "gs-pipe", sizeof "gs-pipe" - 1) == 0 &&
                      WIFEXITED(wst) && WEXITSTATUS(wst) == 0;
        } else {
            close(pfd[0]);
            close(pfd[1]);
            pipe_ok = 0;
        }
    }
    check("process: pipe", pipe_ok);
#endif

    /* dup2: redirect fd 1 to a file, write, then restore. The staging
     * fd is 300 on Linux; the windows fd table holds 64 entries
     * (design S8 4.12), so its slot is a mid-range one. */
#if defined(GS_TARGET_WINDOWS)
#define PST_DUP2_FD 40
#else
#define PST_DUP2_FD 300
#endif
    fflush(stdout);
    int dup_file = open("pst-dup2.tmp", O_CREAT | O_WRONLY | O_TRUNC, 0644);
    int saved_fd = dup2(1, PST_DUP2_FD);
    int redir_ok = dup_file >= 0 && saved_fd == PST_DUP2_FD;
    int r1 = redir_ok ? dup2(dup_file, 1) : -1;
    close(dup_file);
    redir_ok = redir_ok && r1 == 1;
    if (redir_ok) {
        const char msg[] = "redirected";
        write(1, msg, sizeof msg - 1);
    }
    int r2 = redir_ok ? dup2(saved_fd, 1) : -1;
    redir_ok = redir_ok && r2 == 1;
    /* verify the bytes landed in the file. */
    if (redir_ok) {
        int vfd = open("pst-dup2.tmp", O_RDONLY);
        char vbuf[16];
        ssize_t vn = vfd >= 0
            ? read(vfd, vbuf, sizeof vbuf - 1) : -1;
        if (vfd >= 0) {
            close(vfd);
        }
        redir_ok = vn == (ssize_t)(sizeof "redirected" - 1) &&
                   memcmp(vbuf, "redirected",
                          sizeof "redirected" - 1) == 0;
    }
    if (saved_fd >= 0) {
        close(saved_fd);
    }
    unlink("pst-dup2.tmp");
    check("process: dup2", redir_ok);

    /* dup2 same fd: dup2(5, 5) returns 5 and does not close 5. */
    int fd5 = open("pst-dup2same.tmp", O_CREAT | O_RDWR | O_TRUNC, 0644);
    int dup2same_ok = 0;
    if (fd5 >= 0) {
        close(fd5);
    }
    int fd5_open = open("pst-dup2same.tmp", O_RDWR);
    dup2same_ok = fd5_open >= 0;
    if (dup2same_ok) {
        int placed = dup2(fd5_open, 5);
        if (placed == 5) {
            close(fd5_open);
            int rc = dup2(5, 5);
            dup2same_ok = (rc == 5 && fcntl(5, F_GETFD) >= 0);
        } else {
            dup2same_ok = 0;
        }
    }
    if (fcntl(5, F_GETFD) >= 0) {
        close(5);
    }
    unlink("pst-dup2same.tmp");
    check("process: dup2 same fd", dup2same_ok);

    /* system and popen: full run only (need /bin/sh). Windows has no
     * CreateProcessW in S8 (design S8 3.5) and no access() either:
     * the block stays Linux-only, its lines are in the excluded set. */
#if !defined(GS_TARGET_WINDOWS)
    if (access("/bin/sh", X_OK) == 0) {
        int sys_st = system("exit 3");
        check("process: system",
              WIFEXITED(sys_st) && WEXITSTATUS(sys_st) == 3);

        FILE *pp = popen("echo gs-popen-hello", "r");
        char pbuf[64];
        size_t pn = 0;
        if (pp) {
            pn = fread(pbuf, 1, sizeof pbuf - 1, pp);
            pbuf[pn] = '\0';
        }
        int pclose_rc = pp ? pclose(pp) : -1;
        int popen_ok = pp != NULL &&
                       strstr(pbuf, "gs-popen-hello") != NULL &&
                       WIFEXITED(pclose_rc) &&
                       WEXITSTATUS(pclose_rc) == 0;
        /* unknown stream: pclose returns -1 with ECHILD. */
        FILE *fake = fopen("pst-popen-unknown.tmp", "w");
        if (fake) {
            fclose(fake);
        }
        int fake_fd = open("pst-popen-unknown.tmp", O_CREAT | O_WRONLY | O_TRUNC,
                           0644);
        if (fake_fd >= 0) {
            close(fake_fd);
        }
        FILE *unknown_stream = fopen("pst-popen-unknown.tmp", "r");
        int unknown_rc = unknown_stream ? pclose(unknown_stream) : -1;
        if (unknown_stream) {
            fclose(unknown_stream);
        }
        /* the above stream was never recorded by popen: ECHILD */
        popen_ok = popen_ok && unknown_rc == -1 && errno == ECHILD;
        unlink("pst-popen-unknown.tmp");
        check("process: popen", popen_ok);
    }
#endif
}

static volatile int pause_done;
static volatile int pause_hits;

static void pause_handler(int sig) {
    (void)sig;
    pause_hits++;
}

static void *pause_worker(void *arg) {
    (void)arg;
    /* SIGUSR1 is blocked in this thread: the main thread masked it
     * before pthread_create and the mask clones at create time, so the
     * group-directed kills always land in the main thread's pause,
     * never in this loop. */
    while (!pause_done) {
        kill(getpid(), SIGUSR1);
        struct timespec tick = {0, 5000000L}; /* 5 ms */
        nanosleep(&tick, 0);
    }
    return 0;
}

static void test_syscalls(void) {
    /* syscall: the generic six-argument wrapper reaches the same pid
     * the getpid wrapper does; trailing arguments are passed as long. */
    long raw_pid = syscall(SYS_getpid, (long)0, (long)0, (long)0,
                           (long)0, (long)0, (long)0);
    check("syscalls: syscall", raw_pid > 0 && raw_pid == (long)getpid());

    /* pause: block SIGUSR1 before pthread_create, then unblock and
     * sleep in pause until a kill interrupts it with EINTR. The worker
     * keeps signalling until the main thread sets done, so a kill
     * arriving before pause is entered cannot lose the wake. */
    sigset_t block, previous;
    sigemptyset(&block);
    sigaddset(&block, SIGUSR1);
    int blocked = sigprocmask(SIG_BLOCK, &block, &previous);
    struct sigaction action;
    memset(&action, 0, sizeof action);
    action.sa_handler = pause_handler;
    int installed = sigaction(SIGUSR1, &action, 0);
    pthread_t worker;
    int created = pthread_create(&worker, 0, pause_worker, 0);
    int unblocked = sigprocmask(SIG_SETMASK, &previous, 0);
    int pr = pause();
    int pause_errno = errno;
    pause_done = 1;
    void *retval = 0;
    int joined = created == 0 ? pthread_join(worker, &retval) : -1;
    /* errno: a failing open reports the exact errno (ENOENT), not just
     * any error. */
    errno = 0;
    int missing_fd = open("pst-nosuch.tmp", O_RDONLY);
    check("syscalls: pause",
          blocked == 0 && installed == 0 && created == 0 &&
          unblocked == 0 && pr == -1 && pause_errno == EINTR &&
          pause_hits >= 1 && joined == 0 &&
          missing_fd == -1 && errno == ENOENT);
}

/* volatile int, not sig_atomic_t: libgs_c does not define the type. */
static volatile int signal_count;

static void count_handler(int sig) {
    (void)sig;
    signal_count++;
}

static void test_signals(void) {
    /* sigemptyset: a set whose raw bytes are all 0xff, filled through
     * an unsigned long overlay, comes back all-zero bytes. */
    union {
        sigset_t set;
        unsigned long words[sizeof(sigset_t) / sizeof(unsigned long)];
    } dirty;
    sigset_t blank;
    memset(dirty.words, 0xff, sizeof dirty.words);
    memset(&blank, 0, sizeof blank);
    int emptied = sigemptyset(&dirty.set);
    check("signals: sigemptyset",
          emptied == 0 &&
          memcmp(&dirty.set, &blank, sizeof dirty.set) == 0);

    /* sigaddset: SIGUSR1 lands on its own bit, 1 << (signo - 1). */
    sigset_t set;
    sigemptyset(&set);
    check("signals: sigaddset",
          sigaddset(&set, SIGUSR1) == 0 &&
          set == (1UL << (SIGUSR1 - 1)));

    /* sigaction: installing succeeds and a plain query returns the
     * installed handler back. */
    struct sigaction action, got;
    memset(&action, 0, sizeof action);
    action.sa_handler = count_handler;
    int sa_set = sigaction(SIGUSR1, &action, 0);
    int sa_get = sigaction(SIGUSR1, 0, &got);
    check("signals: sigaction",
          sa_set == 0 && sa_get == 0 &&
          got.sa_handler == count_handler);

    /* sigaltstack: the alternate stack registers, reads back with the
     * right base and size, and goes away again; there was none before,
     * so the old state is SS_DISABLE. */
    static char alt[SIGSTKSZ];
    stack_t install = {0};
    install.ss_sp = alt;
    install.ss_size = sizeof alt;
    stack_t before;
    int on = sigaltstack(&install, &before);
    stack_t current;
    int read_back = sigaltstack(0, &current);
    stack_t disable = {0};
    disable.ss_flags = SS_DISABLE;
    int off = sigaltstack(&disable, 0);
    check("signals: sigaltstack",
          on == 0 && read_back == 0 && off == 0 &&
          before.ss_flags == SS_DISABLE &&
          current.ss_sp == alt && current.ss_size == SIGSTKSZ);

    /* raise: the synchronous signal runs the handler exactly once. */
    signal_count = 0;
    int raised = raise(SIGUSR1);
    check("signals: raise", raised == 0 && signal_count == 1);

    /* kill: signal 0 probes the process without delivering anything;
     * a real SIGUSR1 to our own pid (single-threaded here) runs the
     * handler exactly once. */
    int probe0 = kill(getpid(), 0);
    signal_count = 0;
    int sent = kill(getpid(), SIGUSR1);
    check("signals: kill",
          probe0 == 0 && sent == 0 && signal_count == 1);

    /* sigprocmask: the probe bit is really blocked while the probe set
     * is installed, the old mask comes back, and a third probe with an
     * empty set observes the restored mask: the USR1 bit reads clear. */
    sigset_t probe, oldmask, now, empty, final;
    sigemptyset(&probe);
    sigaddset(&probe, SIGUSR1);
    sigemptyset(&empty);
    int mask_set = sigprocmask(SIG_BLOCK, &probe, &oldmask);
    int mask_restored = sigprocmask(SIG_SETMASK, &oldmask, &now);
    int mask_empty = sigprocmask(SIG_BLOCK, &empty, &final);
    check("signals: sigprocmask",
          mask_set == 0 && mask_restored == 0 &&
          (now & (1UL << (SIGUSR1 - 1))) != 0 &&
          mask_empty == 0 &&
          (final & (1UL << (SIGUSR1 - 1))) == 0);
}

/*
 * The threads group. A worker publishes what it saw through a global
 * written before it exits; the join or the deferred drain that follows
 * orders that write with the parent's read, so the hand-off values need
 * no lock. Flags the main thread polls while a worker still runs are
 * volatile ints - no atomics in libgs_c; the mutex orders the handshake.
 */

static pthread_t join_worker_self;
static volatile int join_worker_returned;

static pthread_key_t key_with_dtor;
static int key_payload;
static volatile int key_dtor_calls;
static void *key_dtor_value;

/* An all-zero mutex equals PTHREAD_MUTEX_INITIALIZER. */
static pthread_mutex_t mutex_hold;    /* held by the worker until asked */
static volatile int mutex_worker_holds;
static volatile int mutex_release_request;

static pthread_once_t once_control = PTHREAD_ONCE_INIT;
static volatile int once_calls;

static pthread_mutex_t mutex_wake;
static pthread_cond_t cond_wake;
static volatile int cond_worker_waiting;
static volatile int cond_worker_woke;

static pthread_mutex_t mutex_bcast;
static pthread_cond_t cond_bcast;
static volatile int bcast_waiters;
static volatile int bcast_awake;
/* Set on the wait-assembly timeout: the workers leave without waiting,
 * so the joins cannot hang and the ok-line fails through the flag. */
static volatile int bcast_abort;

static pthread_mutex_t mutex_detach;
static volatile int detach_ready;

static pthread_mutex_t mutex_time;
static pthread_cond_t cond_mono;      /* initialized with CLOCK_MONOTONIC */

static void *join_worker(void *arg) {
    (void)arg;
    join_worker_self = pthread_self();
    pthread_exit((void *)0x5A5A);
    /* Belt-and-braces: pthread_exit is noreturn, yet the optimizer may
     * drop this line even at -O0. */
    join_worker_returned = 1;
    return 0;
}

static void bump_once(void) {
    once_calls++;
}

static void *once_worker(void *arg) {
    (void)arg;
    return (void *)(long)(pthread_once(&once_control, bump_once) == 0);
}

static void key_dtor(void *value) {
    key_dtor_value = value;
    key_dtor_calls++;
}

static void *key_worker(void *arg) {
    (void)arg;
    int set = pthread_setspecific(key_with_dtor, &key_payload);
    void *got = pthread_getspecific(key_with_dtor);
    /* 1 tells the parent that the worker read back what it stored. */
    pthread_exit(set == 0 && got == (void *)&key_payload ? (void *)1
                                                         : (void *)0);
}

static void *mutex_worker(void *arg) {
    (void)arg;
    pthread_mutex_lock(&mutex_hold);
    mutex_worker_holds = 1;
    /* Hold until the parent has probed the mutex: a fixed sleep would
     * make the EBUSY probe a race instead of a property. */
    while (!mutex_release_request) {
        struct timespec tick = {0, 5000000L}; /* 5 ms */
        nanosleep(&tick, 0);
    }
    pthread_mutex_unlock(&mutex_hold);
    return 0;
}

static void *cond_worker(void *arg) {
    (void)arg;
    int rc = -1;
    pthread_mutex_lock(&mutex_wake);
    cond_worker_waiting = 1;
    rc = pthread_cond_wait(&cond_wake, &mutex_wake);
    cond_worker_woke = 1;
    pthread_mutex_unlock(&mutex_wake);
    /* The exit status carries the wait's return code to the joiner. */
    pthread_exit((void *)(long)rc);
}

static void *bcast_worker(void *arg) {
    (void)arg;
    pthread_mutex_lock(&mutex_bcast);
    bcast_waiters++;
    if (bcast_abort) {
        /* The parent gave up on the broadcast: leave without waiting. */
        pthread_mutex_unlock(&mutex_bcast);
        return 0;
    }
    pthread_cond_wait(&cond_bcast, &mutex_bcast);
    bcast_awake++;
    pthread_mutex_unlock(&mutex_bcast);
    return 0;
}

static void *sleep_worker(void *arg) {
    (void)arg;
    struct timespec delay = {0, 20000000L}; /* 20 ms */
    nanosleep(&delay, 0);
    return 0;
}

static void *detach_worker(void *arg) {
    (void)arg;
    /* Publish readiness under the mutex, then sleep long enough that
     * the detach and the refused join land on a running thread, not on
     * one that has already queued its stack. */
    pthread_mutex_lock(&mutex_detach);
    detach_ready = 1;
    pthread_mutex_unlock(&mutex_detach);
    struct timespec delay = {0, 200000000L}; /* 200 ms */
    nanosleep(&delay, 0);
    pthread_exit(0);
}

static void *deferred_worker(void *arg) {
    (void)arg;
    pthread_exit(0);
}

/* Poll a flag another thread sets, up to one second; returns its value. */
static int wait_for(volatile int *flag) {
    for (int i = 0; i < 500 && !*flag; i++) {
        struct timespec tick = {0, 2000000L}; /* 2 ms */
        nanosleep(&tick, 0);
    }
    return *flag;
}

/* Wait for the waiter count to reach want, returning with the mutex held
 * so the signal or broadcast cannot race the waiter. A signal delivered
 * while the caller does not hold the mutex can land between the waiter's
 * predicate write and its sequence read, and would then be lost; the
 * count itself is written under the same mutex, so a caller holding the
 * mutex sees a committed waiter only after its sequence read. */
static int wait_count_locked(pthread_mutex_t *mutex, volatile int *count,
                             int want) {
    for (int i = 0; i < 500; i++) {
        pthread_mutex_lock(mutex);
        if (*count >= want) {
            return 1;
        }
        pthread_mutex_unlock(mutex);
        struct timespec tick = {0, 2000000L}; /* 2 ms */
        nanosleep(&tick, 0);
    }
    return 0;
}

static void test_threads(void) {
    /* create/join/self/exit/equal over one worker. */
    pthread_t worker = 0;
    pthread_t main_self = pthread_self();
    int created = pthread_create(&worker, 0, join_worker, 0);
    check("threads: create", created == 0);

    void *retval = 0;
    int joined = created == 0 ? pthread_join(worker, &retval) : -1;
    check("threads: join", joined == 0);
    check("threads: self",
          main_self != 0 && pthread_self() == main_self &&
          join_worker_self != 0);
    check("threads: exit",
          retval == (void *)0x5A5A && join_worker_returned == 0);
    check("threads: equal",
          pthread_equal(worker, join_worker_self) != 0 &&
          pthread_equal(worker, main_self) == 0);

    /* mutex: init, uncontended trylock, release, held lock. */
    pthread_mutex_t mutex;
    check("threads: mutex_init", pthread_mutex_init(&mutex, 0) == 0);

    int try_free = pthread_mutex_trylock(&mutex);
    int try_busy = pthread_mutex_trylock(&mutex);
    check("threads: mutex_trylock", try_free == 0 && try_busy == EBUSY);

    int unlocked = pthread_mutex_unlock(&mutex);
    int reacquired = pthread_mutex_trylock(&mutex);
    if (reacquired == 0) {
        pthread_mutex_unlock(&mutex);
    }
    check("threads: mutex_unlock", unlocked == 0 && reacquired == 0);

    pthread_t holder;
    int hc = pthread_create(&holder, 0, mutex_worker, 0);
    wait_for(&mutex_worker_holds);
    int probe = hc == 0 ? pthread_mutex_trylock(&mutex_hold) : -1;
    /* The probe must fail with EBUSY while the worker holds the mutex.
     * If it wrongly succeeded, the protocol is broken: fail the line and
     * skip the lock below rather than self-deadlocking on a mutex main
     * now holds, and leave without unlocking a lock the worker still
     * believes it owns. On the normal EBUSY main holds no mutex here. */
    int probe_busy = probe == EBUSY;
    mutex_release_request = 1;
    int locked = probe_busy && mutex_worker_holds
        ? pthread_mutex_lock(&mutex_hold) : -1;
    int relocked = locked == 0 ? pthread_mutex_unlock(&mutex_hold) : -1;
    int hjoined = hc == 0 ? pthread_join(holder, 0) : -1;
    check("threads: mutex_lock",
          probe == EBUSY && locked == 0 && relocked == 0 && hjoined == 0);

    /* condattr and the three condvars: plain, broadcast, monotonic. */
    pthread_condattr_t cattr;
    check("threads: condattr_init", pthread_condattr_init(&cattr) == 0);

    int monotonic = pthread_condattr_setclock(&cattr, CLOCK_MONOTONIC);
    int rejected = pthread_condattr_setclock(&cattr, 0x7fffffff);
    check("threads: condattr_setclock",
          monotonic == 0 && rejected == EINVAL);

    check("threads: cond_init",
          pthread_cond_init(&cond_mono, &cattr) == 0 &&
          pthread_cond_init(&cond_wake, 0) == 0 &&
          pthread_cond_init(&cond_bcast, 0) == 0);

    check("threads: condattr_destroy", pthread_condattr_destroy(&cattr) == 0);

    /* timedwait: a monotonic deadline 60 ms out expires with ETIMEDOUT
     * after the delay, and the wait returns holding the mutex. */
    struct timespec start, stop, deadline;
    clock_gettime(CLOCK_MONOTONIC, &start);
    deadline = start;
    deadline.tv_nsec += 60000000L;
    if (deadline.tv_nsec >= 1000000000L) {
        deadline.tv_sec++;
        deadline.tv_nsec -= 1000000000L;
    }
    pthread_mutex_lock(&mutex_time);
    int timed_out = pthread_cond_timedwait(&cond_mono, &mutex_time, &deadline);
    int time_unlock = pthread_mutex_unlock(&mutex_time);
    clock_gettime(CLOCK_MONOTONIC, &stop);
    long elapsed_ms = (stop.tv_sec - start.tv_sec) * 1000L +
                      (stop.tv_nsec - start.tv_nsec) / 1000000L;
    check("threads: cond_timedwait",
          timed_out == ETIMEDOUT && time_unlock == 0 &&
          elapsed_ms >= 55 && elapsed_ms < 5000);

    /* wait/signal: the signaller holds the waiter's mutex, so the wakeup
     * cannot fall between the predicate write and the sequence read. */
    pthread_t wake_waiter;
    int wc = pthread_create(&wake_waiter, 0, cond_worker, 0);
    int wake_ready = wc == 0
        ? wait_count_locked(&mutex_wake, &cond_worker_waiting, 1) : 0;
    int signalled = wake_ready ? pthread_cond_signal(&cond_wake) : -1;
    int wake_unlock = wake_ready ? pthread_mutex_unlock(&mutex_wake) : -1;
    void *wake_ret = (void *)-1;
    int wjoined = wake_ready ? pthread_join(wake_waiter, &wake_ret) : -1;
    check("threads: cond_wait",
          wjoined == 0 && wake_ret == (void *)0 && cond_worker_woke == 1);
    check("threads: cond_signal",
          signalled == 0 && wake_unlock == 0 && cond_worker_woke == 1);

    /* broadcast: one call wakes all three sleepers, and the count is
     * checked under the same mutex the workers increment under. If the
     * three waiters never assemble within the one-second bound, the
     * timeout path aborts them under the mutex instead of broadcasting:
     * every worker leaves, the joins below complete, and the ok-line
     * fails through the abort flag rather than hanging the run. */
    pthread_t waiters[3];
    int created_all = 1;
    for (int i = 0; i < 3; i++) {
        if (pthread_create(&waiters[i], 0, bcast_worker, 0) != 0) {
            created_all = 0;
        }
    }
    int bcast_ready = created_all
        ? wait_count_locked(&mutex_bcast, &bcast_waiters, 3) : 0;
    if (created_all && !bcast_ready) {
        pthread_mutex_lock(&mutex_bcast);
        bcast_abort = 1;
        pthread_cond_broadcast(&cond_bcast);
        pthread_mutex_unlock(&mutex_bcast);
    }
    int broadcast = bcast_ready ? pthread_cond_broadcast(&cond_bcast) : -1;
    int bcast_unlock = bcast_ready ? pthread_mutex_unlock(&mutex_bcast) : -1;
    int bcast_joined = 1;
    for (int i = 0; created_all && i < 3; i++) {
        if (pthread_join(waiters[i], 0) != 0) {
            bcast_joined = 0;
        }
    }
    check("threads: cond_broadcast",
          broadcast == 0 && bcast_unlock == 0 && created_all && bcast_joined &&
          bcast_awake == 3 && bcast_abort == 0);

    /* once: the initializer runs exactly once across the worker and the
     * main thread, and both callers report success. */
    pthread_t once_thread;
    int oc = pthread_create(&once_thread, 0, once_worker, 0);
    int once_ret = pthread_once(&once_control, bump_once);
    void *worker_once = 0;
    int once_joined = oc == 0 ? pthread_join(once_thread, &worker_once) : -1;
    check("threads: once",
          once_ret == 0 && once_joined == 0 && worker_once == (void *)1 &&
          once_calls == 1);

    /* keys: the destructor receives the value the worker stored, and the
     * value stays in that thread, so the main thread sees NULL. */
    int kc = pthread_key_create(&key_with_dtor, key_dtor);
    check("threads: key_create", kc == 0 && key_with_dtor < PTHREAD_KEYS_MAX);

    pthread_t key_thread;
    int kt = kc == 0 ? pthread_create(&key_thread, 0, key_worker, 0) : -1;
    void *key_ret = 0;
    int kjoined = kt == 0 ? pthread_join(key_thread, &key_ret) : -1;
    check("threads: setspecific",
          kjoined == 0 && key_ret == (void *)1 && key_dtor_calls == 1 &&
          key_dtor_value == (void *)&key_payload);
    check("threads: getspecific",
          kc == 0 && pthread_getspecific(key_with_dtor) == NULL);

    int deleted = pthread_key_delete(key_with_dtor);
    int deleted_again = pthread_key_delete(key_with_dtor);
    check("threads: key_delete", deleted == 0 && deleted_again == EINVAL);

    /* attributes: a fresh attr reads as joinable; set/get round trip,
     * NULL pointers rejected, and getattr_np describes a live thread's
     * stack. */
    pthread_attr_t attr;
    int ai = pthread_attr_init(&attr);
    int fresh_state = -1;
    int fresh_get = ai == 0
        ? pthread_attr_getdetachstate(&attr, &fresh_state) : -1;
    check("threads: attr_init",
          ai == 0 && fresh_get == 0 &&
          fresh_state == PTHREAD_CREATE_JOINABLE);

    int set_detach = pthread_attr_setdetachstate(&attr,
                                                 PTHREAD_CREATE_DETACHED);
    int set_detach_bad = pthread_attr_setdetachstate(&attr, 42);
    check("threads: attr_setdetachstate",
          set_detach == 0 && set_detach_bad == EINVAL);

    int detach_state = -1;
    int get_detach = pthread_attr_getdetachstate(&attr, &detach_state);
    int get_detach_null = pthread_attr_getdetachstate(0, &detach_state);
    check("threads: attr_getdetachstate",
          get_detach == 0 && detach_state == PTHREAD_CREATE_DETACHED &&
          get_detach_null == EINVAL);

    int set_size = pthread_attr_setstacksize(&attr, 65536);
    int set_size_bad = pthread_attr_setstacksize(&attr, 4096);
    check("threads: attr_setstacksize",
          set_size == 0 && set_size_bad == EINVAL);

    size_t attr_size = 0;
    int get_size = pthread_attr_getstacksize(&attr, &attr_size);
    check("threads: attr_getstacksize", get_size == 0 && attr_size == 65536);

    pthread_t sleeper;
#if !defined(GS_TARGET_WINDOWS)
    int sc = pthread_create(&sleeper, 0, sleep_worker, 0);
    pthread_attr_t live;
    int get_np = sc == 0 ? pthread_getattr_np(sleeper, &live) : -1;
    int get_np_null = pthread_getattr_np(0, &live);
    check("threads: attr_getattr_np",
          get_np == 0 && get_np_null == EINVAL &&
          live.stackaddr != NULL && live.stacksize > 0);

    void *stack_addr = 0;
    size_t stack_bytes = 0;
    int get_stack = get_np == 0
        ? pthread_attr_getstack(&live, &stack_addr, &stack_bytes) : -1;
    check("threads: attr_getstack",
          get_stack == 0 && stack_addr == live.stackaddr &&
          stack_bytes == live.stacksize);
    if (sc == 0) {
        pthread_join(sleeper, 0);
    }
#else
    /* No windows form: the OS owns a worker's stack and only the
     * calling thread's limits are readable (design S8 4.7). Both lines
     * sit in POSIX_SYMBOLS_WINDOWS_EXCLUDED. */
    (void)sleeper;
#endif

    /* detach: a joinable worker can be detached, and the detached thread
     * is no longer joinable. The handshake keeps the worker alive across
     * both calls: main proceeds only after the worker has published
     * detach_ready under the mutex and gone into a 200 ms sleep, so the
     * detach and the join act on a running thread instead of racing its
     * exit, scheduler-independent. */
    pthread_t detach_thread;
#if !defined(GS_TARGET_WINDOWS)
    size_t deferred_start = __gs_deferred_total();
#else
    /* The deferred list is a Linux mechanism; the windows detached
     * worker releases its own record (the line below stays excluded
     * from the windows set with the rest of the deferred checks). */
    size_t deferred_start = 0;
#endif
    int dt = pthread_create(&detach_thread, 0, detach_worker, 0);
    int detach_wait = dt == 0
        ? wait_count_locked(&mutex_detach, &detach_ready, 1) : 0;
    int detach_unlock = detach_wait
        ? pthread_mutex_unlock(&mutex_detach) : -1;
    int detached = dt == 0 && detach_wait && detach_unlock == 0
        ? pthread_detach(detach_thread) : -1;
    int settled = -1;
    if (detached == 0) {
        struct timespec settle = {0, 5000000L}; /* 5 ms */
        settled = nanosleep(&settle, 0);
    }
    int detach_join = detached == 0 ? pthread_join(detach_thread, 0) : -1;
    check("threads: detach",
          detach_wait == 1 && detach_unlock == 0 && detached == 0 &&
          settled == 0 && detach_join == EINVAL);

    /* Three more workers are created detached through the attribute. */
    int spawn_ok = 1;
    for (int i = 0; i < 3; i++) {
        pthread_t spawned;
        if (pthread_create(&spawned, &attr, deferred_worker, 0) != 0) {
            spawn_ok = 0;
        }
    }
    check("threads: attr_destroy", pthread_attr_destroy(&attr) == 0);

    /* deferred: every detached exit enqueues its stack, the cumulative
     * total accounts for all four, and the explicit drain leaves none.
     * Windows has no deferred list (the OS owns the stack, the exit
     * frees the record); the spawn proves the detached attr accepted. */
    size_t expected = deferred_start + 4;
    size_t reached = expected;
#if !defined(GS_TARGET_WINDOWS)
    reached = __gs_deferred_total();
    for (int i = 0; i < 1000 && reached < expected; i++) {
        struct timespec tick = {0, 2000000L}; /* 2 ms */
        nanosleep(&tick, 0);
        reached = __gs_deferred_total();
    }
    __gs_deferred_drain();
    size_t pending = __gs_deferred_count();
    check("threads: deferred",
          spawn_ok && reached >= expected && pending == 0);
#endif

    /* Everything goes back to its initializer state. */
    check("threads: mutex_destroy",
          pthread_mutex_destroy(&mutex) == 0 &&
          pthread_mutex_destroy(&mutex_hold) == 0 &&
          pthread_mutex_destroy(&mutex_wake) == 0 &&
          pthread_mutex_destroy(&mutex_bcast) == 0 &&
          pthread_mutex_destroy(&mutex_detach) == 0 &&
          pthread_mutex_destroy(&mutex_time) == 0);
    check("threads: cond_destroy",
          pthread_cond_destroy(&cond_wake) == 0 &&
          pthread_cond_destroy(&cond_bcast) == 0 &&
          pthread_cond_destroy(&cond_mono) == 0);
}

static volatile int alarm_hits;
static volatile int alarm_done;

static void alarm_handler(int sig) {
    (void)sig;
    alarm_hits++;
}

static void *alarm_worker(void *arg) {
    (void)arg;
    while (!alarm_done) {
        struct timespec tick = {0, 50000000L};
        nanosleep(&tick, 0);
        kill(getpid(), SIGALRM);
    }
    return 0;
}

/*
 * S7 group stubs. Each owning task fills its group and adds that
 * group's ok-lines to check.py's expected sets in the same commit:
 * process -> Task 5 (extends the existing group above with
 * fork/exec/pipe), termios -> Task 6, sync2 and format -> Task 7. Until
 * then they print nothing and every comparison stays as-is.
 */
static void test_net(void) {
    /* socketpair: two connected AF_UNIX stream descriptors; sendmsg
     * with one iovec writes, recvmsg reads the same bytes back, and
     * msg_flags stays clear - this also exercises the kernel msghdr
     * and iovec layouts at runtime, beyond the header asserts. */
    int sv[2] = {-1, -1};
#if !defined(GS_TARGET_WINDOWS)
    int paired = socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0 &&
                 sv[0] >= 0 && sv[1] >= 0 && sv[0] != sv[1];
#else
    {
        int _ls = socket(AF_INET, SOCK_STREAM, 0);
        struct sockaddr_in _la;
        memset(&_la, 0, sizeof _la);
        _la.sin_family = AF_INET;
        _la.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        _la.sin_port = 0;
        socklen_t _ll = sizeof _la;
        int _ok = _ls >= 0 && bind(_ls, (struct sockaddr *)&_la, sizeof _la) == 0 &&
                  getsockname(_ls, (struct sockaddr *)&_la, &_ll) == 0 &&
                  listen(_ls, 1) == 0;
        int _c = _ok ? socket(AF_INET, SOCK_STREAM, 0) : -1;
        int _conn = _ok && _c >= 0 &&
                    connect(_c, (struct sockaddr *)&_la, sizeof _la) == 0;
        int _s = _conn ? accept(_ls, 0, 0) : -1;
        if (_ls >= 0) close(_ls);
        if (_s >= 0 && _c >= 0) { sv[0] = _s; sv[1] = _c; }
    }
    int paired = sv[0] >= 0 && sv[1] >= 0 && sv[0] != sv[1];
#endif
    const char message[] = "pair";
    struct iovec out_iov;
    out_iov.iov_base = (void *)message;
    out_iov.iov_len = sizeof message;
    struct msghdr out_msg;
    memset(&out_msg, 0, sizeof out_msg);
    out_msg.msg_iov = &out_iov;
    out_msg.msg_iovlen = 1;
    int sent = paired ? (int)sendmsg(sv[0], &out_msg, 0) : -1;
    char in_buf[16];
    struct iovec in_iov;
    in_iov.iov_base = in_buf;
    in_iov.iov_len = sizeof in_buf;
    struct msghdr in_msg;
    memset(&in_msg, 0, sizeof in_msg);
    in_msg.msg_iov = &in_iov;
    in_msg.msg_iovlen = 1;
    int got = sent == (int)sizeof message
                  ? (int)recvmsg(sv[1], &in_msg, 0) : -1;
    check("net: socketpair",
          sent == (int)sizeof message &&
          got == (int)sizeof message &&
          memcmp(in_buf, message, sizeof message) == 0 &&
          in_msg.msg_flags == 0);
    close(sv[0]);
    close(sv[1]);

    /* udp sendto recvfrom: two unconnected sockets bound to loopback
     * port 0; the sender sends one datagram to the port getsockname
     * reported for the receiver, the receiver gets the same bytes back
     * from the loopback address. poll guards recvfrom, so a lost
     * datagram fails the check instead of hanging the gate. */
    int sender = socket(AF_INET, SOCK_DGRAM, 0);
    int receiver = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in rx_addr;
    memset(&rx_addr, 0, sizeof rx_addr);
    rx_addr.sin_family = AF_INET;
    rx_addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    rx_addr.sin_port = 0;
    int bound = sender >= 0 && receiver >= 0 &&
                bind(receiver, (struct sockaddr *)&rx_addr,
                     sizeof rx_addr) == 0;
    socklen_t rx_len = sizeof rx_addr;
    bound = bound &&
            getsockname(receiver, (struct sockaddr *)&rx_addr,
                        &rx_len) == 0;
    const char datagram[] = "udp";
    int sent_udp = bound
        ? (int)sendto(sender, datagram, sizeof datagram, 0,
                      (struct sockaddr *)&rx_addr, rx_len)
        : -1;
    struct pollfd rx_poll;
    rx_poll.fd = receiver;
    rx_poll.events = POLLIN;
    rx_poll.revents = 0;
    int ready = sent_udp == (int)sizeof datagram
                    ? poll(&rx_poll, 1, 1000) : -1;
    struct sockaddr_in from_addr;
    socklen_t from_len = sizeof from_addr;
    int got_udp = ready == 1
        ? (int)recvfrom(receiver, in_buf, sizeof in_buf, 0,
                        (struct sockaddr *)&from_addr, &from_len)
        : -1;
    check("net: udp sendto recvfrom",
          got_udp == (int)sizeof datagram &&
          memcmp(in_buf, datagram, sizeof datagram) == 0 &&
          from_addr.sin_family == AF_INET &&
          from_addr.sin_addr.s_addr == htonl(INADDR_LOOPBACK) &&
          from_addr.sin_port != 0);
    if (sender >= 0) {
        close(sender);
    }
    if (receiver >= 0) {
        close(receiver);
    }

    /* tcp loopback: listen, connect, accept, echo one message, then
     * getpeername on the client must report the listener's address.
     * SO_REUSEADDR keeps rebinding a TIME_WAIT listener harmless. */
    int listener = socket(AF_INET, SOCK_STREAM, 0);
    int client = socket(AF_INET, SOCK_STREAM, 0);
    int one = 1;
    struct sockaddr_in listen_addr;
    memset(&listen_addr, 0, sizeof listen_addr);
    listen_addr.sin_family = AF_INET;
    listen_addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    listen_addr.sin_port = 0;
    int listening = listener >= 0 && client >= 0 &&
                    setsockopt(listener, SOL_SOCKET, SO_REUSEADDR,
                               &one, sizeof one) == 0 &&
                    bind(listener, (struct sockaddr *)&listen_addr,
                         sizeof listen_addr) == 0 &&
                    listen(listener, 4) == 0;
    socklen_t listen_len = sizeof listen_addr;
    listening = listening &&
                getsockname(listener, (struct sockaddr *)&listen_addr,
                            &listen_len) == 0;
    int connected = listening &&
                    connect(client, (struct sockaddr *)&listen_addr,
                            sizeof listen_addr) == 0;
    struct sockaddr accepted_addr;
    socklen_t accepted_len = sizeof accepted_addr;
    int server = connected ? accept(listener, &accepted_addr,
                                    &accepted_len) : -1;
    const char request[] = "ping";
    int sent_tcp = server >= 0
        ? (int)send(client, request, sizeof request, 0) : -1;
    struct pollfd server_poll;
    server_poll.fd = server;
    server_poll.events = POLLIN;
    server_poll.revents = 0;
    int server_ready = sent_tcp == (int)sizeof request
        ? poll(&server_poll, 1, 1000) : -1;
    int got_tcp = server_ready == 1
        ? (int)recv(server, in_buf, sizeof in_buf, 0) : -1;
    int echoed = got_tcp == (int)sizeof request
        ? (int)send(server, in_buf, (size_t)got_tcp, 0) : -1;
    struct pollfd client_poll;
    client_poll.fd = client;
    client_poll.events = POLLIN;
    client_poll.revents = 0;
    int client_ready = echoed == got_tcp ? poll(&client_poll, 1, 1000) : -1;
    int back = client_ready == 1
        ? (int)recv(client, in_buf, sizeof in_buf, 0) : -1;
    struct sockaddr_in client_peer;
    socklen_t client_peer_len = sizeof client_peer;
    int named = client >= 0 &&
                getpeername(client, (struct sockaddr *)&client_peer,
                            &client_peer_len) == 0;
    check("net: tcp loopback",
          server >= 0 &&
          back == (int)sizeof request &&
          memcmp(in_buf, request, sizeof request) == 0 &&
          named &&
          client_peer.sin_family == AF_INET &&
          client_peer.sin_addr.s_addr == htonl(INADDR_LOOPBACK) &&
          client_peer.sin_port == listen_addr.sin_port &&
          shutdown(client, SHUT_RDWR) == 0);
    close(listener);
    close(client);
    if (server >= 0) {
        close(server);
    }

    /* setsockopt getsockopt: SO_REUSEADDR round-trips the value that
     * was set, and SO_TYPE reports what socket() created. */
    int sock = socket(AF_INET, SOCK_DGRAM, 0);
    int reuse = 0;
    socklen_t opt_len = sizeof reuse;
    int options = sock >= 0 &&
                  setsockopt(sock, SOL_SOCKET, SO_REUSEADDR,
                             &one, sizeof one) == 0 &&
                  getsockopt(sock, SOL_SOCKET, SO_REUSEADDR,
                             &reuse, &opt_len) == 0 &&
                  reuse == 1;
    int sock_type = 0;
    opt_len = sizeof sock_type;
    options = options &&
              getsockopt(sock, SOL_SOCKET, SO_TYPE, &sock_type,
                         &opt_len) == 0 &&
              sock_type == SOCK_DGRAM &&
              opt_len == sizeof sock_type;
    check("net: setsockopt getsockopt", options);
    if (sock >= 0) {
        close(sock);
    }

    /* poll: a fresh socketpair end is writable without waiting, the
     * reading end reports POLLIN only once data arrived, and a POLLIN
     * wait with no data and a 1 ms timeout expires with no bits. */
#if !defined(GS_TARGET_WINDOWS)
    int pv[2] = {-1, -1};
    int made = socketpair(AF_UNIX, SOCK_STREAM, 0, pv) == 0;
    struct pollfd both[2];
    both[0].fd = pv[0];
    both[0].events = POLLIN;
    both[0].revents = 0;
    both[1].fd = pv[1];
    both[1].events = POLLOUT;
    both[1].revents = 0;
    int writable = made ? poll(both, 2, 0) : -1;
    int wr0 = both[0].revents;
    int wr1 = both[1].revents;
    const char byte[] = "x";
    int wrote = writable == 1 ? (int)write(pv[1], byte, 1) : -1;
    struct pollfd reads;
    reads.fd = pv[0];
    reads.events = POLLIN;
    reads.revents = 0;
    int readable = wrote == 1 ? poll(&reads, 1, 0) : -1;
    /* revents is captured right after each poll: the next poll
     * overwrites it. */
    int rd = readable == 1 ? reads.revents : -1;
    int drained = readable == 1 ? (int)read(pv[0], in_buf, 1) : -1;
    int empty = drained == 1 ? poll(&reads, 1, 1) : -1;
    int em = empty == 0 ? reads.revents : -1;
    check("net: poll",
          writable == 1 &&
          wr0 == 0 &&
          wr1 == POLLOUT &&
          readable == 1 &&
          rd == POLLIN &&
          empty == 0 &&
          em == 0);
#else
    {
        int _ls = socket(AF_INET, SOCK_STREAM, 0);
        struct sockaddr_in _la;
        memset(&_la, 0, sizeof _la);
        _la.sin_family = AF_INET;
        _la.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        _la.sin_port = 0;
        socklen_t _ll = sizeof _la;
        int _ok = _ls >= 0 && bind(_ls, (struct sockaddr *)&_la, sizeof _la) == 0 &&
                  getsockname(_ls, (struct sockaddr *)&_la, &_ll) == 0 &&
                  listen(_ls, 1) == 0;
        int _c = _ok ? socket(AF_INET, SOCK_STREAM, 0) : -1;
        int _conn = _ok && _c >= 0 &&
                    connect(_c, (struct sockaddr *)&_la, sizeof _la) == 0;
        int _s = _conn ? accept(_ls, 0, 0) : -1;
        struct pollfd _wp;
        _wp.fd = _c;
        _wp.events = POLLOUT;
        _wp.revents = 0;
        int _wr = _conn ? poll(&_wp, 1, 0) : -1;
        check("net: poll",
              _wr == 1 && (_wp.revents & POLLOUT) != 0);
        if (_s >= 0) close(_s);
        if (_c >= 0) close(_c);
        if (_ls >= 0) close(_ls);
    }
#endif

#if !defined(GS_TARGET_WINDOWS)
    /* select: after FD_SET of both ends and FD_CLR of the reading end,
     * only the writing end of a fresh socketpair is reported. */
    fd_set writes;
    FD_ZERO(&writes);
    FD_SET(pv[0], &writes);
    FD_SET(pv[1], &writes);
    FD_CLR(pv[0], &writes);
    struct timeval timeout;
    timeout.tv_sec = 0;
    timeout.tv_usec = 0;
    int selected = made ? select(pv[1] + 1, 0, &writes, 0, &timeout) : -1;
    check("net: select",
          selected == 1 &&
          FD_ISSET(pv[1], &writes) &&
          !FD_ISSET(pv[0], &writes));
    close(pv[0]);
    close(pv[1]);
#endif

    /* inet_pton inet_ntop: v4 and v6 round-trip through the wire bytes
     * and the canonical text, malformed input is rejected with 0. */
    struct in_addr v4;
    char text4[INET_ADDRSTRLEN];
    int v4_ok = inet_pton(AF_INET, "127.0.0.1", &v4) == 1 &&
                inet_ntop(AF_INET, &v4, text4, sizeof text4) == text4 &&
                strcmp(text4, "127.0.0.1") == 0;
    int v4_bad = inet_pton(AF_INET, "999.0.0.1", &v4) == 0 &&
                 inet_pton(AF_INET, "1.2.3", &v4) == 0 &&
                 inet_pton(AF_INET, "1.2.3.4.5", &v4) == 0 &&
                 inet_pton(AF_INET, "01.2.3.4", &v4) == 0 &&
                 inet_pton(AF_INET, "1.2.3.04", &v4) == 0 &&
                 inet_pton(AF_INET, "001.2.3.4", &v4) == 0;
    struct in6_addr v6;
    char text6[INET6_ADDRSTRLEN];
    int v6_ok = inet_pton(AF_INET6, "::1", &v6) == 1 &&
                inet_ntop(AF_INET6, &v6, text6, sizeof text6) == text6 &&
                strcmp(text6, "::1") == 0 &&
                inet_pton(AF_INET6, "2001:db8::1", &v6) == 1 &&
                inet_ntop(AF_INET6, &v6, text6, sizeof text6) == text6 &&
                strcmp(text6, "2001:db8::1") == 0 &&
                inet_pton(AF_INET6, "::ffff:192.168.1.1", &v6) == 1 &&
                memcmp(v6.s6_addr + 12, "\xc0\xa8\x01\x01", 4) == 0 &&
                inet_ntop(AF_INET6, &v6, text6, sizeof text6) == text6 &&
                strcmp(text6, "::ffff:192.168.1.1") == 0;
    int v6_bad = inet_pton(AF_INET6, ":::", &v6) == 0 &&
                 inet_pton(AF_INET6, "1::2::3", &v6) == 0 &&
                 inet_pton(AF_INET6, "12345::", &v6) == 0 &&
                 inet_pton(AF_INET6, "1:2", &v6) == 0 &&
                 inet_pton(AF_INET6, "1:2:3:4:5:6:7:8:9", &v6) == 0 &&
                 inet_pton(AF_INET6, "1:2:3:4:5:6:7:1.2.3.4", &v6) == 0 &&
                 inet_pton(AF_INET6, "::01.2.3.4", &v6) == 0;
    check("net: inet_pton_ntop", v4_ok && v4_bad && v6_ok && v6_bad);

#if !defined(GS_TARGET_WINDOWS)
    /* ppoll eintr: a helper thread raises SIGALRM while the main
     * thread waits in ppoll with no data and no timeout; the library
     * must return -1/EINTR, not retry (Review Focus 1, design 4.11).
     * The mask is blocked around pthread_create so the worker inherits
     * it, then restored before ppoll: the process-directed signal has
     * exactly one unblocked destination, the main thread's ppoll. The
     * worker keeps signalling until the main thread reports the hit,
     * so a kill landing before ppoll is entered cannot lose the wake. */
    int ev[2] = {-1, -1};
    alarm_hits = 0;
    alarm_done = 0;
    sigset_t mask;
    sigset_t previous;
    sigemptyset(&mask);
    sigaddset(&mask, SIGALRM);
    struct sigaction alarm_action;
    memset(&alarm_action, 0, sizeof alarm_action);
    alarm_action.sa_handler = alarm_handler;
    int blocked = sigprocmask(SIG_BLOCK, &mask, &previous) == 0;
    int installed = blocked && sigaction(SIGALRM, &alarm_action, 0) == 0;
    pthread_t worker;
    int created = installed && socketpair(AF_UNIX, SOCK_STREAM, 0, ev) == 0
        ? pthread_create(&worker, 0, alarm_worker, 0)
        : -1;
    int restored = created == 0 &&
                   sigprocmask(SIG_SETMASK, &previous, 0) == 0;
    struct pollfd wait_read;
    wait_read.fd = ev[0];
    wait_read.events = POLLIN;
    wait_read.revents = 0;
    int interrupted = restored ? ppoll(&wait_read, 1, 0, 0) : 0;
    int eintr_errno = interrupted == -1 ? errno : 0;
    alarm_done = 1;
    if (created == 0) {
        pthread_join(worker, 0);
    }
    check("net: ppoll eintr",
          interrupted == -1 &&
          eintr_errno == EINTR &&
          alarm_hits >= 1);
    close(ev[0]);
    close(ev[1]);
#endif

#if !defined(GS_TARGET_WINDOWS)
    /* ppoll sigmask: exercises the sixth pselect6/ppoll argument - the
     * kernel receives the mask by pointer and its size. SIGALRM is
     * installed, blocked, and raised so it sits pending; ppoll with
     * that same mask must NOT be interrupted by the pending signal and
     * must expire with 0, which also proves the sigsetsize argument
     * was accepted (a wrong size returns -1/EINVAL). On restore the
     * pending signal is finally delivered and counted. */
    int mv[2] = {-1, -1};
    sigset_t blocked_mask;
    sigset_t blocked_prev;
    sigemptyset(&blocked_mask);
    sigaddset(&blocked_mask, SIGALRM);
    int masked = sigprocmask(SIG_BLOCK, &blocked_mask, &blocked_prev) == 0;
    int masked_installed = masked &&
                           sigaction(SIGALRM, &alarm_action, 0) == 0;
    alarm_hits = 0;
    int raised = masked_installed && socketpair(AF_UNIX, SOCK_STREAM, 0,
                                                mv) == 0
        ? raise(SIGALRM) == 0 : 0;
    struct pollfd mask_wait;
    mask_wait.fd = mv[0];
    mask_wait.events = POLLIN;
    mask_wait.revents = 0;
    struct timespec masked_timeout = {0, 50000000L};
    int expired = raised ? ppoll(&mask_wait, 1, &masked_timeout,
                                 &blocked_mask) : -2;
    /* The pending signal cannot be delivered while blocked, so no hit
     * may arrive before the mask is restored. */
    int hits_during = alarm_hits;
    int masked_restored = sigprocmask(SIG_SETMASK, &blocked_prev, 0) == 0;
    check("net: ppoll sigmask",
          expired == 0 &&
          hits_during == 0 &&
          masked_restored &&
          alarm_hits >= 1);
    close(mv[0]);
    close(mv[1]);
#endif

    /* getaddrinfo numeric: a dotted-quad node with AI_NUMERICHOST never
     * consults files or DNS. hints.ai_socktype is left 0, the resolver's
     * documented default (SOCK_STREAM entries, one per address). */
    struct addrinfo ga_hints;
    memset(&ga_hints, 0, sizeof ga_hints);
    ga_hints.ai_flags = AI_NUMERICHOST;
    ga_hints.ai_family = AF_UNSPEC;
    struct addrinfo *ga = NULL;
    int ga_rc = getaddrinfo("127.0.0.1", "80", &ga_hints, &ga);
    struct sockaddr_in *ga_in = ga
        ? (struct sockaddr_in *)ga->ai_addr : 0;
    int ga_ok = ga_rc == 0 && ga != NULL &&
                ga->ai_family == AF_INET &&
                ga->ai_socktype == SOCK_STREAM &&
                ga->ai_protocol == IPPROTO_TCP &&
                ga->ai_addrlen == sizeof(struct sockaddr_in) &&
                ga->ai_next == NULL &&
                ga_in && ga_in->sin_family == AF_INET &&
                ga_in->sin_port == htons(80) &&
                ga_in->sin_addr.s_addr == htonl(INADDR_LOOPBACK);
    freeaddrinfo(ga);
    /* a non-numeric node with AI_NUMERICHOST fails without touching
     * anything: EAI_NONAME and no list. */
    ga = (struct addrinfo *)1;
    int ga_bad = getaddrinfo("not-a-host.invalid", "80", &ga_hints, &ga);
    ga_ok = ga_ok && ga_bad == EAI_NONAME && ga == NULL;
    check("net: getaddrinfo numeric", ga_ok);

#if !defined(GS_TARGET_WINDOWS)
    /* getaddrinfo hosts: a private hosts file through GS_LIBC_HOSTS_FILE.
     * The negative lookup runs with GS_LIBC_RESOLV_FILE pointed at an
     * EMPTY file: the DNS stage has no servers, so nothing ever leaves
     * the machine - no real DNS in a mandatory gate (Review Focus 3). */
    const char hosts_path[] = "pst-hosts.tmp";
    FILE *hosts_fp = fopen(hosts_path, "w");
    int hosts_written = hosts_fp != NULL;
    if (hosts_fp) {
        fputs("# made-up names, RFC 5737 documentation addresses\n"
              "203.0.113.10 pst-example.invalid pst-alias.invalid\n"
              "2001:db8::10 pst-example.invalid\n",
              hosts_fp);
        hosts_written = fclose(hosts_fp) == 0;
    }
    const char resolv_path[] = "pst-resolv.tmp";
    FILE *resolv_fp = fopen(resolv_path, "w");
    int resolv_written = resolv_fp != NULL;
    if (resolv_fp) {
        resolv_written = fclose(resolv_fp) == 0;
    }
    int env_set = hosts_written && resolv_written &&
                  setenv("GS_LIBC_HOSTS_FILE", hosts_path, 1) == 0 &&
                  setenv("GS_LIBC_RESOLV_FILE", resolv_path, 1) == 0;
    ga_hints.ai_flags = 0;
    ga = NULL;
    int hosts_rc = env_set
        ? getaddrinfo("pst-example.invalid", "443", &ga_hints, &ga) : -1;
    /* both families of the matching lines, in file order. */
    int hosts_ok = hosts_rc == 0 && ga != NULL &&
                   ga->ai_family == AF_INET &&
                   ((struct sockaddr_in *)ga->ai_addr)->sin_addr.s_addr ==
                       htonl(0xCB00710Au) &&
                   ((struct sockaddr_in *)ga->ai_addr)->sin_port ==
                       htons(443) &&
                   ga->ai_next != NULL &&
                   ga->ai_next->ai_family == AF_INET6 &&
                   ((struct sockaddr_in6 *)ga->ai_next->ai_addr)
                           ->sin6_addr.s6_addr[0] == 0x20 &&
                   ((struct sockaddr_in6 *)ga->ai_next->ai_addr)
                           ->sin6_addr.s6_addr[1] == 0x01 &&
                   ((struct sockaddr_in6 *)ga->ai_next->ai_addr)
                           ->sin6_addr.s6_addr[15] == 0x10;
    freeaddrinfo(ga);
    /* the alias column matches too. */
    ga = NULL;
    int alias_rc = env_set
        ? getaddrinfo("pst-alias.invalid", "0", &ga_hints, &ga) : -1;
    hosts_ok = hosts_ok && alias_rc == 0 && ga != NULL &&
               ga->ai_family == AF_INET &&
               ((struct sockaddr_in *)ga->ai_addr)->sin_addr.s_addr ==
                   htonl(0xCB00710Au);
    freeaddrinfo(ga);
    /* negative lookup: unknown name, no servers -> EAI_NONAME. */
    ga = (struct addrinfo *)1;
    int neg_rc = env_set
        ? getaddrinfo("pst-nxdomain.invalid", "80", &ga_hints, &ga) : -1;
    hosts_ok = hosts_ok && neg_rc == EAI_NONAME && ga == NULL;
    unsetenv("GS_LIBC_HOSTS_FILE");
    unsetenv("GS_LIBC_RESOLV_FILE");
    unlink(hosts_path);
    unlink(resolv_path);
    check("net: getaddrinfo hosts", hosts_ok);
#endif

    /* getnameinfo numeric: no reverse DNS by design (spec 4.1), the
     * host is always the inet_ntop form. v4-mapped prints dotted per
     * the library's inet_ntop policy (::ffff:a.b.c.d). */
    struct sockaddr_in gn4;
    memset(&gn4, 0, sizeof gn4);
    gn4.sin_family = AF_INET;
    gn4.sin_port = htons(80);
    gn4.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    struct sockaddr_in6 gn6;
    memset(&gn6, 0, sizeof gn6);
    gn6.sin6_family = AF_INET6;
    gn6.sin6_port = htons(443);
    inet_pton(AF_INET6, "::1", &gn6.sin6_addr);
    struct sockaddr_in6 gnm;
    memset(&gnm, 0, sizeof gnm);
    gnm.sin6_family = AF_INET6;
    gnm.sin6_port = htons(8080);
    inet_pton(AF_INET6, "::ffff:192.168.1.1", &gnm.sin6_addr);
    char host_buf[NI_MAXHOST];
    char serv_buf[NI_MAXSERV];
    int gn4_rc = getnameinfo((struct sockaddr *)&gn4, sizeof gn4,
                             host_buf, sizeof host_buf,
                             serv_buf, sizeof serv_buf, 0);
    int gn4_ok = gn4_rc == 0 &&
                 strcmp(host_buf, "127.0.0.1") == 0 &&
                 strcmp(serv_buf, "80") == 0;
    int gn6_rc = getnameinfo((struct sockaddr *)&gn6, sizeof gn6,
                             host_buf, sizeof host_buf,
                             serv_buf, sizeof serv_buf, 0);
    int gn6_ok = gn6_rc == 0 &&
                 strcmp(host_buf, "::1") == 0 &&
                 strcmp(serv_buf, "443") == 0;
    char mapped_buf[NI_MAXHOST];
    int gnm_rc = getnameinfo((struct sockaddr *)&gnm, sizeof gnm,
                             mapped_buf, sizeof mapped_buf, 0, 0, 0);
    int gnm_ok = gnm_rc == 0 &&
                 strcmp(mapped_buf, "::ffff:192.168.1.1") == 0;
    int gnr_rc = getnameinfo((struct sockaddr *)&gn4, sizeof gn4,
                             host_buf, sizeof host_buf,
                             serv_buf, sizeof serv_buf, NI_NAMEREQD);
#if !defined(GS_TARGET_WINDOWS)
    check("net: getnameinfo numeric",
          gn4_ok && gn6_ok && gnm_ok && gnr_rc == EAI_NONAME);
#else
    check("net: getnameinfo numeric", gn4_ok && gn6_ok && gnm_ok);
#endif

    /* getaddrinfo(NULL): loopback entries per wanted family. The
     * v6-only branch once dereferenced a NULL tail (review C1), so
     * both families are pinned here. */
    struct addrinfo null_hints;
    memset(&null_hints, 0, sizeof null_hints);
    null_hints.ai_family = AF_INET;
    struct addrinfo *nr = NULL;
    int n4_rc = getaddrinfo(NULL, "80", &null_hints, &nr);
    int n4_ok = n4_rc == 0 && nr != NULL &&
                nr->ai_family == AF_INET &&
                ((struct sockaddr_in *)nr->ai_addr)->sin_addr.s_addr ==
                    htonl(INADDR_LOOPBACK) &&
                nr->ai_next == NULL;
    freeaddrinfo(nr);
    null_hints.ai_family = AF_INET6;
    nr = NULL;
    int n6_rc = getaddrinfo(NULL, "80", &null_hints, &nr);
    int n6_ok = n6_rc == 0 && nr != NULL &&
                nr->ai_family == AF_INET6 &&
                nr->ai_next == NULL &&
                ((struct sockaddr_in6 *)nr->ai_addr)
                        ->sin6_addr.s6_addr[15] == 1;
    freeaddrinfo(nr);
    check("net: getaddrinfo null v4", n4_ok);
    check("net: getaddrinfo null v6", n6_ok);

    /* unsetenv of an inherited variable after a setenv append once
     * freed a pointer from the start-up envp (review C2); the leak is
     * documented and must not crash. */
    int up_ok = setenv("GS_LIBC_T4_PROBE", "1", 0) == 0 &&
                unsetenv("PATH") == 0 &&
                getenv("PATH") == NULL &&
                unsetenv("GS_LIBC_T4_PROBE") == 0 &&
                getenv("GS_LIBC_T4_PROBE") == NULL;
    check("net: unsetenv path", up_ok);

    /* salen smaller than sa_family_t must fail with EAI_FAMILY before
     * the family field is read at all (review I1). */
    int ss_rc = getnameinfo((struct sockaddr *)&gn4, 1,
                            host_buf, sizeof host_buf, 0, 0, 0);
    check("net: getnameinfo short salen", ss_rc == EAI_FAMILY);

#if !defined(GS_TARGET_WINDOWS)
    /* dns optional: opt-in only. Printed when GS_LIBC_S7_DNS=1 AND a
     * real A query succeeds; in every other case nothing is printed,
     * and check.py expects the line only when the same variable is set
     * (never in the chroot set). Bounded cost: one A query, at most
     * three servers x two attempts x a 1 s timeout each (8 s max). */
    const char *dns_opt_in = getenv("GS_LIBC_S7_DNS");
    if (dns_opt_in && strcmp(dns_opt_in, "1") == 0) {
        struct addrinfo dns_hints;
        memset(&dns_hints, 0, sizeof dns_hints);
        dns_hints.ai_family = AF_INET;
        struct addrinfo *dns_res = NULL;
        int dns_rc = getaddrinfo("example.com", "80", &dns_hints,
                                 &dns_res);
        if (dns_rc == 0 && dns_res != NULL &&
            dns_res->ai_family == AF_INET &&
            dns_res->ai_addr != NULL) {
            printf("ok net: dns optional\n");
        }
        freeaddrinfo(dns_res);
    }
#endif
}

static void test_termios(void) {
    /* isatty: a pipe is not a terminal; fd 0's status is not asserted. */
    int fds[2];
    int pipe_ok = pipe(fds) == 0;
    check("termios: isatty",
          pipe_ok && isatty(fds[0]) == 0);
    if (pipe_ok) {
        close(fds[0]);
        close(fds[1]);
    }

    /* Every termios op on a socketpair fd fails with ENOTTY: the ioctl
     * numbers (TCGETS/TCSETS/TCSBRK/TCFLSH/TCXONC) are exercised here. */
    int sv[2];
    int sp_ok = socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0;
    struct termios ts;
    int tc_rc = sp_ok ? tcgetattr(sv[0], &ts) : -1;
    int tc_errno = sp_ok ? errno : 0;
    int tsb_rc = sp_ok ? tcsendbreak(sv[0], 0) : -1;
    int tsb_errno = sp_ok ? errno : 0;
    int tf_rc = sp_ok ? tcflow(sv[0], TCOON) : -1;
    int tf_errno = sp_ok ? errno : 0;
    int tfh_rc = sp_ok ? tcflush(sv[0], TCIFLUSH) : -1;
    int tfh_errno = sp_ok ? errno : 0;
    int sp_close = sp_ok ? close(sv[0]) == 0 && close(sv[1]) == 0 : 1;
    check("termios: tcgetattr enotty",
          sp_ok && tc_rc == -1 && tc_errno == ENOTTY &&
          tsb_rc == -1 && tsb_errno == ENOTTY &&
          tf_rc == -1 && tf_errno == ENOTTY &&
          tfh_rc == -1 && tfh_errno == ENOTTY && sp_close);

    /* cfmakeraw: deterministic clearing/setting of flags. */
    struct termios t = {0};
    t.c_iflag = 0xFFFFFFFFu;
    t.c_oflag = 0xFFFFFFFFu;
    t.c_cflag = 0;
    t.c_lflag = 0xFFFFFFFFu;
    cfmakeraw(&t);
    check("termios: cfmakeraw",
          t.c_iflag == 0 && t.c_oflag == 0 && t.c_lflag == 0 &&
          (t.c_cflag & CSIZE) == CS8 && (t.c_cflag & CREAD) != 0);

    /* tcgets real: full run only — on a real tty fd 0 yields tcgetattr
     * success. Under the gate, the full run has a pty as stdin; the
     * chroot run has /dev/null, so isatty(0) is false there. */
    if (isatty(0)) {
        struct termios cur;
        check("termios: tcgets real", tcgetattr(0, &cur) == 0);
    }
}

/* Barrier across two real threads: both must pass, and exactly one of
 * them is the serial thread. */
static pthread_barrier_t gs_barrier;
static volatile int gs_barrier_serial_count;
static volatile int gs_barrier_done;

static void *barrier_thread(void *arg) {
    (void)arg;
    int r = pthread_barrier_wait(&gs_barrier);
    if (r == PTHREAD_BARRIER_SERIAL_THREAD) {
        __atomic_add_fetch(&gs_barrier_serial_count, 1, __ATOMIC_RELAXED);
    }
    gs_barrier_done = 1;
    return NULL;
}

static int barrier_run(void) {
    if (pthread_barrier_init(&gs_barrier, NULL, 2) != 0) {
        return 0;
    }
    gs_barrier_serial_count = 0;
    gs_barrier_done = 0;
    pthread_t t;
    if (pthread_create(&t, NULL, barrier_thread, NULL) != 0) {
        pthread_barrier_destroy(&gs_barrier);
        return 0;
    }
    int r = pthread_barrier_wait(&gs_barrier);
    int mine = r == 0 || r == PTHREAD_BARRIER_SERIAL_THREAD;
    pthread_join(t, NULL);
    pthread_barrier_destroy(&gs_barrier);
    /* Exactly one thread saw the serial value: the last arriver gets it,
     * so it is either ours or the helper's, never both and never none. */
    int serial_count;
    __atomic_load(&gs_barrier_serial_count, &serial_count, __ATOMIC_RELAXED);
    return mine && gs_barrier_done && serial_count == 1;
}

/* rwlock writer preference: a waiting writer must block new readers.
 * The reader thread only enters after the writer releases. */
static pthread_rwlock_t gs_rw;
static volatile int gs_reader_in;
static volatile int gs_writer_released;

static void *rwlock_reader(void *arg) {
    (void)arg;
    /* A pending writer is what the main thread holds; this rdlock must
     * wait for it (writer preference), then succeed. */
    int r = pthread_rwlock_rdlock(&gs_rw);
    gs_reader_in = 1;
    if (r == 0) {
        pthread_rwlock_unlock(&gs_rw);
    }
    return NULL;
}

static int rwlock_run(void) {
    if (pthread_rwlock_init(&gs_rw, NULL) != 0) {
        return 0;
    }
    if (pthread_rwlock_wrlock(&gs_rw) != 0) {
        pthread_rwlock_destroy(&gs_rw);
        return 0;
    }
    gs_reader_in = 0;
    gs_writer_released = 0;
    pthread_t t;
    if (pthread_create(&t, NULL, rwlock_reader, NULL) != 0) {
        pthread_rwlock_unlock(&gs_rw);
        pthread_rwlock_destroy(&gs_rw);
        return 0;
    }
    struct timespec ts = {0, 80000000};
    nanosleep(&ts, NULL);
    int blocked = gs_reader_in == 0;
    gs_writer_released = 1;
    pthread_rwlock_unlock(&gs_rw);
    pthread_join(t, NULL);
    pthread_rwlock_destroy(&gs_rw);
    return blocked && gs_reader_in == 1;
}

/* atexit: the child registers three handlers appending their order to a
 * file and calls exit(); the parent verifies the LIFO order 3,2,1 and
 * that the flush happened after the handlers. */
static void atexit_write(const char *mark) {
    int fd = open("pst-atexit.tmp", O_WRONLY | O_APPEND | O_CREAT, 0644);
    if (fd >= 0) {
        (void)write(fd, mark, strlen(mark));
        close(fd);
    }
}

static void atexit_h1(void) { atexit_write("1"); }
static void atexit_h2(void) { atexit_write("2"); }
static void atexit_h3(void) { atexit_write("3"); }

static int atexit_run(void) {
    unlink("pst-atexit.tmp");
    pid_t p = fork();
    if (p == 0) {
        atexit(atexit_h1);
        atexit(atexit_h2);
        atexit(atexit_h3);
        atexit_write("0");
        exit(0);
    }
    if (p < 0) {
        return 0;
    }
    int wst = 0;
    waitpid(p, &wst, 0);
    int ok = WIFEXITED(wst) && WEXITSTATUS(wst) == 0;
    char buf[8] = {0};
    int fd = open("pst-atexit.tmp", O_RDONLY);
    ssize_t n = fd >= 0 ? read(fd, buf, sizeof buf - 1) : -1;
    if (fd >= 0) {
        close(fd);
    }
    unlink("pst-atexit.tmp");
    /* "0" is the child's marker before exit; handlers run LIFO: 3,2,1. */
    return ok && n == 4 && memcmp(buf, "0321", 4) == 0;
}

static void test_sync2(void) {
    /* sem init post wait */
    sem_t sem;
    int r = sem_init(&sem, 0, 0);
    check("sync2: sem init post wait", r == 0);
    r = sem_post(&sem);
    check("sync2: sem init post wait", r == 0);
    r = sem_wait(&sem);
    check("sync2: sem init post wait", r == 0);
    sem_destroy(&sem);

    /* sem trywait */
    sem_init(&sem, 0, 0);
    r = sem_trywait(&sem);
    check("sync2: sem trywait", r == -1 && errno == EAGAIN);
    sem_post(&sem);
    r = sem_trywait(&sem);
    check("sync2: sem trywait", r == 0);
    sem_destroy(&sem);

    /* sem timedwait timeout */
    sem_init(&sem, 0, 0);
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += 0; ts.tv_nsec += 10000000; /* 10 ms */
    r = sem_timedwait(&sem, &ts);
    check("sync2: sem timedwait timeout", r == -1 && errno == ETIMEDOUT);
    sem_destroy(&sem);

    /* sem open close unlink (full-only). Linux needs /dev/shm; the
     * windows named semaphore is a kernel object with no filesystem
     * and no /dev/shm, so it runs unconditionally there. The named
     * getvalue probe rides in the same line: the documented deviation
     * (design S8 4.14) makes a named sem_getvalue fail with EINVAL. */
#if defined(GS_TARGET_WINDOWS)
    sem_unlink("/test_sem");
    sem_t *ns = sem_open("/test_sem", O_CREAT | O_EXCL, 0644, 1);
    if (ns != SEM_FAILED) {
        int named_value = -2;
        int named_get = sem_getvalue(ns, &named_value);
        check("sync2: sem open close unlink",
              named_get == -1 && errno == EINVAL);
        r = sem_close(ns);
        check("sync2: sem open close unlink", r == 0);
        r = sem_unlink("/test_sem");
        check("sync2: sem open close unlink", r == 0);
    }
#else
    if (access("/dev/shm", F_OK) == 0) {
        /* Leftovers from an aborted run must not fail the EXCL open. */
        sem_unlink("/test_sem");
        sem_t *ns = sem_open("/test_sem", O_CREAT | O_EXCL, 0644, 1);
        if (ns != SEM_FAILED) {
            r = sem_close(ns);
            check("sync2: sem open close unlink", r == 0);
            r = sem_unlink("/test_sem");
            check("sync2: sem open close unlink", r == 0);
        }
    }
    /* else: /dev/shm missing, silently skip - the ok-line belongs to
     * POSIX_SYMBOLS_FULL_ONLY and never prints under chroot. */
#endif

#if !defined(GS_TARGET_WINDOWS)
    /* sem cross process (full-only): MAP_SHARED over /dev/shm plus a
     * fork; there is no fork on the windows target, and the line is in
     * POSIX_SYMBOLS_WINDOWS_EXCLUDED. */
    if (access("/dev/shm", F_OK) == 0) {
        pid_t cp = fork();
        if (cp == 0) {
            sem_t *c = sem_open("/test_cross", O_CREAT, 0644, 0);
            if (c != SEM_FAILED) {
                sem_wait(c);
                sem_close(c);
                sem_unlink("/test_cross");
            }
            _exit(0);
        }
        if (cp > 0) {
            sem_t *p = sem_open("/test_cross", O_CREAT, 0644, 1);
            if (p != SEM_FAILED) {
                sem_post(p);
                int wst; waitpid(cp, &wst, 0);
                sem_close(p);
                sem_unlink("/test_cross");
                check("sync2: sem cross process", WIFEXITED(wst) && WEXITSTATUS(wst) == 0);
            } else {
                int wst; waitpid(cp, &wst, 0);
                check("sync2: sem cross process", 0);
            }
        } else {
            check("sync2: sem cross process", 0);
        }
    }
    /* else: /dev/shm missing, silently skip. */
#endif /* not GS_TARGET_WINDOWS: no fork, line excluded on windows */

    /* rwlock writer-preference: a pending writer blocks new readers. */
    check("sync2: rwlock", rwlock_run());

    /* barrier: two real threads, so the last-arriver WAKE path is
     * exercised, not just the CAS. */
    check("sync2: barrier", barrier_run());

#if !defined(GS_TARGET_WINDOWS)
    /* atexit: LIFO order through a real exit() in the child. The
     * windows form needs the self-exec mechanics of design 3.3 (no
     * fork on this target) and lands with the Task 8 fixture work. */
    check("sync2: atexit", atexit_run());
#endif
}

static void test_format(void) {
    char buf[64];
    int ni;
    long nl;
    short ns;
    signed char nsc;

    /* %n: bytes emitted so far. */
    memset(buf, 0, sizeof buf);
    int r = snprintf(buf, sizeof buf, "abc%n", &ni);
    check("format: %n", r == 3 && ni == 3);

    /* %ln: same width on LP64. */
    nl = -1;
    memset(buf, 0, sizeof buf);
    r = snprintf(buf, sizeof buf, "ab%ln", &nl);
    check("format: %ln", r == 2 && nl == 2);

    /* %hn: halfword store. */
    ns = -1;
    memset(buf, 0, sizeof buf);
    r = snprintf(buf, sizeof buf, "ab%hn", &ns);
    check("format: %hn", r == 2 && ns == 2);

    /* %hhn: byte store. */
    nsc = -1;
    memset(buf, 0, sizeof buf);
    r = snprintf(buf, sizeof buf, "ab%hhn", &nsc);
    check("format: %hhn", r == 2 && nsc == 2);

    /* Truncation: %n keeps the position in the format's output (glibc
     * reports 3 for a size-2 snprintf of "abc%n"); the return value
     * stays the untruncated length and the buffer holds what fit. */
    ni = -1;
    memset(buf, 0, sizeof buf);
    r = snprintf(buf, 2, "abc%n", &ni);
    /* size 2 holds one character plus NUL; the count and the return
     * value keep the untruncated format position (glibc: 3, 3). */
    check("format: %n snprintf truncation", r == 3 && ni == 3 && buf[0] == 'a' && buf[1] == 0);
}

int main(int argc, char **argv) {
    selftest_argv0 = argv[0];
    /* Child of the exec-self test: re-executed with this flag, prints
     * its marker and exits 75 (design 4.12). */
    if (argc >= 2 && strcmp(argv[1], "--selftest-child") == 0) {
        printf("selftest child: exec self\n");
        return 75;
    }

    test_memory();
    test_strings();
    test_stdio();
    test_files();
    test_dirs();
    test_qsort();
    test_time();
    test_threads();
    test_net();
    test_sync2();
    test_format();
#if !defined(GS_TARGET_WINDOWS)
    test_process();
    test_syscalls();
    test_signals();
    test_termios();
#endif
    cleanup();
    if (failures) {
        return 1;
    }
    printf("ok posix selftest\n");
    return 0;
}
