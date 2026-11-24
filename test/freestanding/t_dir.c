#include <dirent.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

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

    write(1, "ok dir\n", 7);
    return 0;
}
