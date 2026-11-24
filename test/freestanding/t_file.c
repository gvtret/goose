#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

static void errno_set(int value) { errno = value; }
static int errno_get(void) { return errno; }

int main(void) {
    int fd = open("t_file.tmp", O_CREAT | O_TRUNC | O_WRONLY, 0644);
    if (fd < 0) {
        return 1;
    }
    if (write(fd, "abcd", 4) != 4) {
        return 2;
    }
    close(fd);

    fd = open("t_file.tmp", O_RDONLY);
    char b[8];
    if (read(fd, b, 8) != 4 || b[1] != 'b') {
        return 3;
    }
    if (lseek(fd, 0, SEEK_SET) != 0) {
        return 4;
    }
    close(fd);

    struct stat st;
    if (stat("t_file.tmp", &st) || st.st_size != 4) {
        return 5;
    }
    if (rename("t_file.tmp", "t_file.ren") || unlink("t_file.ren")) {
        return 6;
    }

    errno_set(0);
    if (open("t_file.missing", O_RDONLY) != -1 || errno_get() != ENOENT) {
        return 7;
    }
    int bad = 99;
    if (write(bad, "x", 1) != -1 || errno_get() != EBADF) {
        return 8;
    }

    write(1, "ok file\n", 8);
    return 0;
}
