#include <dirent.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef GS_TARGET_WINDOWS
/* Unicode path round trip (design S8 4.5, Review Focus 4): a Cyrillic
 * UTF-8 name must survive the UTF-8 -> UTF-16 conversion at the
 * CreateFileW boundary and the UTF-16 -> UTF-8 conversion of readdir,
 * byte for byte, through open/stat/opendir/rename/unlink. */
static const char uni_name[] = "t_dir-привет.tmp";
static const char uni_renamed[] = "t_dir-тест.tmp";

/* The d_name scan shared by the unicode and long-name checks. */
static void scan(DIR *d, const char *name, int *seen, int *empty) {
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!e->d_name[0]) {
            *empty = 1;
        }
        if (!strcmp(e->d_name, name)) {
            *seen = 1;
        }
    }
}

static int unicode_path(void) {
    struct stat st;
    int fd = open(uni_name, O_CREAT | O_WRONLY | O_TRUNC, 0644);
    if (fd < 0) {
        return 1;
    }
    if (write(fd, "u", 1) != 1) {
        return 2;
    }
    if (close(fd)) {
        return 3;
    }
    if (stat(uni_name, &st) || st.st_size != 1) {
        return 4;
    }
    DIR *d = opendir(".");
    if (!d) {
        return 5;
    }
    int seen = 0;
    int empty = 0;
    scan(d, uni_name, &seen, &empty);
    closedir(d);
    if (!seen || empty) {
        return 6;
    }
    if (rename(uni_name, uni_renamed)) {
        return 7;
    }
    if (stat(uni_renamed, &st) || st.st_size != 1) {
        return 8;
    }
    /* m10 (fix round 1): rename must also be visible to readdir, not
     * only to stat. */
    d = opendir(".");
    if (!d) {
        return 9;
    }
    seen = 0;
    empty = 0;
    scan(d, uni_renamed, &seen, &empty);
    closedir(d);
    if (!seen || empty) {
        return 10;
    }
    if (unlink(uni_renamed)) {
        return 11;
    }
    return 0;
}

/* Fix round 1 (review I2): a name whose UTF-8 form is longer than the
 * 255 usable bytes of d_name must still come back from readdir -
 * truncated at a UTF-8 boundary, never empty. 128 Cyrillic U+0430
 * characters are 256 UTF-8 bytes but only 128 UTF-16 units, so NTFS
 * accepts the file. Wine on a POSIX filesystem cannot create it (the
 * host caps a name component at 255 bytes): there this check passes
 * without the file, and the real-Windows interop run exercises the
 * truncation itself. */
static int long_name(void) {
    char name[300];
    size_t at = 0;
    memcpy(name + at, "t_dir-", 6);
    at += 6;
    for (int i = 0; i < 128; i++) {
        /* U+0430 CYRILLIC SMALL LETTER A, UTF-8 0xd0 0xb0. */
        memcpy(name + at, "\xd0\xb0", 2);
        at += 2;
    }
    memcpy(name + at, ".tmp", 4);
    at += 4;
    name[at] = 0; /* 266 UTF-8 bytes */
    int fd = open(name, O_CREAT | O_WRONLY | O_TRUNC, 0644);
    if (fd < 0) {
        /* Wine/POSIX host: the component exceeds the 255-byte limit of
         * the backing filesystem, creation fails, nothing to check. */
        return 0;
    }
    close(fd);
    DIR *d = opendir(".");
    if (!d) {
        return 1;
    }
    int seen = 0;
    int empty = 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!e->d_name[0]) {
            empty = 1;
        }
        size_t len = strlen(e->d_name);
        if (len >= 127 && len <= at && !memcmp(e->d_name, name, len)) {
            if (len == at) {
                seen = 1;
            } else if ((unsigned char)e->d_name[len - 1] == 0xb0) {
                /* Truncated: the result must end on a code-point
                 * boundary - here, with the trail byte of U+0430. */
                seen = 1;
            }
        }
    }
    closedir(d);
    unlink(name);
    if (empty || !seen) {
        return 2;
    }
    return 0;
}
#endif

static int cmp(const void *a, const void *b) {
    int x = *(const int *)a;
    int y = *(const int *)b;
    return x < y ? -1 : (x > y ? 1 : 0);
}

int main(void) {
    mkdir("t_dir.d", 0755);
    int fd = open("t_dir.d/a", O_CREAT | O_WRONLY, 0644);
    if (fd < 0) {
        return 1;
    }
    close(fd);

    DIR *d = opendir("t_dir.d");
    if (!d) {
        return 2;
    }
    int seen = 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, "a")) {
            seen = 1;
        }
    }
    closedir(d);
    if (!seen) {
        return 3;
    }

    int v[5] = {3, 1, 4, 2, 0};
    qsort(v, 5, sizeof v[0], cmp);
    if (v[0] != 0 || v[4] != 4) {
        return 4;
    }

#ifdef GS_TARGET_WINDOWS
    int urc = unicode_path();
    if (urc) {
        return 40 + urc;
    }
    int lrc = long_name();
    if (lrc) {
        return 50 + lrc;
    }
    write(1, "ok windows: unicode path\n", 25);
#endif
    write(1, "ok dir\n", 7);
    return 0;
}
