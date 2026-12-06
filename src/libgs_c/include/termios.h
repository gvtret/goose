#ifndef GS_TERMIOS_H
#define GS_TERMIOS_H

#include <stddef.h>

typedef unsigned int tcflag_t;
typedef unsigned char cc_t;
typedef unsigned int speed_t;

#define NCCS 19

/* The kernel's struct termios (asm-generic/termbits.h): four flag
 * words, the line-discipline byte and 19 control characters. No
 * trailing speed fields - the speeds live in c_cflag under CBAUD -
 * and no winsize (S7 has no public ioctl, so TIOCGWINSZ is not
 * exposed). 36 bytes on both 64-bit targets (Task 1 probe). */
struct termios {
    tcflag_t c_iflag;
    tcflag_t c_oflag;
    tcflag_t c_cflag;
    tcflag_t c_lflag;
    cc_t c_line;
    cc_t c_cc[NCCS];
};

_Static_assert(sizeof(struct termios) == 36,
               "struct termios must match the kernel layout");
_Static_assert(offsetof(struct termios, c_line) == 16,
               "termios c_line offset must match the kernel layout");
_Static_assert(offsetof(struct termios, c_cc) == 17,
               "termios c_cc offset must match the kernel layout");

int tcgetattr(int fd, struct termios *termios_p);
int tcsetattr(int fd, int optional_actions,
              const struct termios *termios_p);
int tcsendbreak(int fd, int duration);
int tcdrain(int fd);
int tcflush(int fd, int queue_selector);
int tcflow(int fd, int action);
void cfmakeraw(struct termios *termios_p);
speed_t cfgetispeed(const struct termios *termios_p);
speed_t cfgetospeed(const struct termios *termios_p);
int cfsetispeed(struct termios *termios_p, speed_t speed);
int cfsetospeed(struct termios *termios_p, speed_t speed);

#endif
