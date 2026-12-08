#ifdef GS_TARGET_WINDOWS
#include <win/win_base.h>

/* The windows entry has no write() until the stdio task lands: the
 * hello goes out through kernel32 directly (the only import surface
 * Task 2 allows). */
int main(int argc, char **argv) {
    const char msg[] = "ok windows: hello\n";
    DWORD written = 0;
    HANDLE out;
    (void)argc; (void)argv;
    out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (out == NULL || out == INVALID_HANDLE_VALUE) return 2;
    if (!WriteFile(out, msg, sizeof msg - 1, &written, 0)) return 2;
    return written == sizeof msg - 1 ? 0 : 2;
}
#else
#include <unistd.h>

int main(int argc, char **argv) {
    const char msg[] = "ok hello\n";
    (void)argc; (void)argv;
    return write(1, msg, sizeof msg - 1) == (int)(sizeof msg - 1) ? 0 : 2;
}
#endif
