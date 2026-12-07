#include <errno.h>
#include <sys/syscall.h>
#include <termios.h>
#include <unistd.h>

#include "internal.h"

/*
 * ioctl numbers from kernel asm-generic/ioctls.h:
 *  TCGETS 0x5401, TCSETS 0x5402, TCSETSW 0x5403, TCSETSF 0x5404,
 *  TCSBRK 0x5409, TCXONC 0x540A, TCFLSH 0x540B.
 *  TIOCGWINSZ 0x5413 is NOT used (S7 has no public ioctl).
 */

/* Speeds live in c_cflag & CBAUD like the kernel's struct termios;
 * c_cflag holds the single baud word for both input and output. */

void cfmakeraw(struct termios *termios_p) {
    if (termios_p == NULL) {
        return;
    }
    /* Clear c_iflag: disable all input processing */
    termios_p->c_iflag = 0;
    /* Clear c_oflag: disable all output processing */
    termios_p->c_oflag = 0;
    /* Clear c_lflag: disable echo, line editing, signal generation */
    termios_p->c_lflag = 0;
    /* Set c_cflag: 8-bit chars, no parity, no stop bits, enable receiver */
    termios_p->c_cflag = CS8 | CREAD;
}

speed_t cfgetispeed(const struct termios *termios_p) {
    return termios_p->c_cflag & CBAUD;
}

int cfsetispeed(struct termios *termios_p, speed_t speed) {
    /* The kernel keeps one baud word for input and output; a zero
     * speed means "same as output", leaving it untouched. */
    if (termios_p == NULL || (speed != 0 && speed & ~CBAUD)) {
        errno = EINVAL;
        return -1;
    }
    if (speed != 0) {
        termios_p->c_cflag &= ~CBAUD;
        termios_p->c_cflag |= speed;
    }
    return 0;
}

speed_t cfgetospeed(const struct termios *termios_p) {
    return termios_p->c_cflag & CBAUD;
}

int cfsetospeed(struct termios *termios_p, speed_t speed) {
    if (termios_p == NULL || speed & ~CBAUD) {
        errno = EINVAL;
        return -1;
    }
    termios_p->c_cflag &= ~CBAUD;
    termios_p->c_cflag |= speed;
    return 0;
}

static long ioctl_result(long result) {
    if (result < 0) {
        errno = (int)-result;
        return -1;
    }
    return result;
}

int tcgetattr(int fd, struct termios *termios_p) {
    if (termios_p == NULL) {
        errno = EINVAL;
        return -1;
    }
    long result = __gs_syscall6(SYS_ioctl, fd, TCGETS, (long)termios_p,
                                0, 0, 0);
    return (int)ioctl_result(result);
}

int tcsetattr(int fd, int optional_actions, const struct termios *termios_p) {
    if (termios_p == NULL) {
        errno = EINVAL;
        return -1;
    }
    /* Map optional_actions to ioctl flags */
    int request;
    switch (optional_actions) {
    case TCSANOW:
        request = TCSETS;
        break;
    case TCSADRAIN:
        request = TCSETSW;
        break;
    case TCSAFLUSH:
        request = TCSETSF;
        break;
    default:
        errno = EINVAL;
        return -1;
    }
    long result = __gs_syscall6(SYS_ioctl, fd, request, (long)termios_p,
                                0, 0, 0);
    return (int)ioctl_result(result);
}

int tcsendbreak(int fd, int duration) {
    /* Linux ignores the argument: TCSBRK with 0 sends a break. */
    (void)duration;
    long result = __gs_syscall6(SYS_ioctl, fd, TCSBRK, 0, 0, 0, 0);
    return (int)ioctl_result(result);
}

int tcdrain(int fd) {
    /* On Linux, TCSBRK with a nonzero argument waits for output
     * to drain. */
    long result = __gs_syscall6(SYS_ioctl, fd, TCSBRK, 1, 0, 0, 0);
    return (int)ioctl_result(result);
}

int tcflush(int fd, int queue_selector) {
    long result = __gs_syscall6(SYS_ioctl, fd, TCFLSH, queue_selector,
                                0, 0, 0);
    return (int)ioctl_result(result);
}

int tcflow(int fd, int action) {
    long result = __gs_syscall6(SYS_ioctl, fd, TCXONC, action, 0, 0, 0);
    return (int)ioctl_result(result);
}

int isatty(int fd) {
    /* TCGETS on a non-terminal returns ENOTTY; on a terminal it
     * succeeds. No errno is required by POSIX; record ENOTTY for
     * diagnostic value. */
    struct termios buf;
    long result = __gs_syscall6(SYS_ioctl, fd, TCGETS, (long)&buf,
                                0, 0, 0);
    if (result < 0) {
        errno = ENOTTY;
        return 0;
    }
    return 1;
}