#include <unistd.h>

int main(int argc, char **argv) {
    const char msg[] = "ok hello\n";
    (void)argc; (void)argv;
    return write(1, msg, sizeof msg - 1) == (int)(sizeof msg - 1) ? 0 : 2;
}
