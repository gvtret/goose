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
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, uni_name)) {
            seen = 1;
        }
    }
    closedir(d);
    if (!seen) {
        return 6;
    }
    if (rename(uni_name, uni_renamed)) {
        return 7;
    }
    if (stat(uni_renamed, &st) || st.st_size != 1) {
        return 8;
    }
    if (unlink(uni_renamed)) {
        return 9;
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
    write(1, "ok windows: unicode path\n", 25);
#endif
    write(1, "ok dir\n", 7);
    return 0;
}
