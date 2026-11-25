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
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

/*
 * The numbers the wrappers and the kernel exchange verbatim must match
 * the kernel's exact values on this ABI.
 */
_Static_assert(EAGAIN == 11, "EAGAIN must match the Linux value");
_Static_assert(EINVAL == 22, "EINVAL must match the Linux value");
_Static_assert(SA_RESTORER == 0x04000000,
               "SA_RESTORER must match the kernel flag");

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
    unlink("pst-sym.lnk");
    unlink("pst-sym.target");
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

    /* lstat on a regular file must report the file itself; the symlink
     * it can also describe arrives below. */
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

    /* symlink through the raw syscall (SYS_symlink = 88, always six
     * arguments), then readlink resolves the link to the target name. */
    int tf = open("pst-sym.target", O_CREAT | O_WRONLY | O_TRUNC, 0644);
    int tc = tf >= 0 ? close(tf) : -1;
    int sl = tc == 0
        ? (int)syscall(SYS_symlink, (long)"pst-sym.target",
                       (long)"pst-sym.lnk", 0, 0, 0, 0)
        : -1;
    char link_target[64];
    ssize_t rl = sl == 0
        ? readlink("pst-sym.lnk", link_target, sizeof link_target) : -1;
    check("files: readlink",
          sl == 0 && rl == (ssize_t)strlen("pst-sym.target") &&
          memcmp(link_target, "pst-sym.target", (size_t)rl) == 0);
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

    /* getppid: never this process; the kernel reports 0 for a parent
     * outside the PID namespace, which the chroot run creates. */
    pid_t ppid = getppid();
    check("process: getppid",
          ppid >= 0 && ppid != pid && getppid() == ppid);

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
          environ != NULL && count > 0 && seen_marker &&
          sizeof(environ) == sizeof(char **));

    /* sysconf: page size and the online CPU count are positive. */
    check("process: sysconf",
          sysconf(_SC_PAGESIZE) > 0 &&
          sysconf(_SC_NPROCESSORS_ONLN) > 0);

    /* sched_yield: one yield reports success. */
    check("process: sched_yield", sched_yield() == 0);

    /* getentropy: fills the requested 16 bytes and they are not all
     * zero. */
    unsigned char entropy[16] = {0};
    int ge = getentropy(entropy, sizeof entropy);
    int any = 0;
    for (size_t i = 0; i < sizeof entropy; i++) {
        any |= entropy[i] != 0;
    }
    check("process: getentropy", ge == 0 && any);

    /* getrlimit: the stack limit reads back positive; the unlimited
     * value (all ones) is positive too in unsigned arithmetic. */
    struct rlimit limit;
    int gr = getrlimit(RLIMIT_STACK, &limit);
    check("process: getrlimit", gr == 0 && limit.rlim_cur > 0);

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
     * the getpid wrapper does. */
    long raw_pid = syscall(SYS_getpid, 0, 0, 0, 0, 0, 0);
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
    check("syscalls: pause",
          blocked == 0 && installed == 0 && created == 0 &&
          unblocked == 0 && pr == -1 && pause_errno == EINTR &&
          pause_hits >= 1 && joined == 0 &&
          sizeof(errno) == sizeof(int));
}

static int signal_count;

static void count_handler(int sig) {
    (void)sig;
    signal_count++;
}

static void test_signals(void) {
    /* sigemptyset: the empty set is the zero word of the right width. */
    sigset_t empty;
    check("signals: sigemptyset",
          sigemptyset(&empty) == 0 && empty == 0 &&
          sizeof(sigset_t) == sizeof(unsigned long));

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

    /* kill: signal 0 probes the process without delivering anything. */
    check("signals: kill", kill(getpid(), 0) == 0);

    /* sigprocmask: the probe bit is really blocked while the probe set
     * is installed, and the old mask comes back. */
    sigset_t probe, oldmask, now;
    sigemptyset(&probe);
    sigaddset(&probe, SIGUSR1);
    int mask_set = sigprocmask(SIG_BLOCK, &probe, &oldmask);
    int mask_restored = sigprocmask(SIG_SETMASK, &oldmask, &now);
    check("signals: sigprocmask",
          mask_set == 0 && mask_restored == 0 &&
          (now & (1UL << (SIGUSR1 - 1))) != 0);
}

int main(void) {
    test_memory();
    test_strings();
    test_stdio();
    test_files();
    test_dirs();
    test_qsort();
    test_time();
    test_process();
    test_syscalls();
    test_signals();
    cleanup();
    if (failures) {
        return 1;
    }
    printf("ok posix selftest\n");
    return 0;
}
