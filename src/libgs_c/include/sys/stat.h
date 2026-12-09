#ifndef GS_SYS_STAT_H
#define GS_SYS_STAT_H

#include <stddef.h>
#include <sys/types.h>

/* The kernel struct stat layout is target-specific and the wrappers
 * pass this struct straight to newfstatat/fstat, so it must match the
 * target kernel: x86-64 has st_nlink at 16 in 144 bytes, aarch64 (64
 * bit) follows asm-generic/stat.h with st_mode at 16 in 128 bytes and
 * st_size at 48 on both. Windows has no kernel struct to mirror - the
 * Task 4 stat/fstat fill ours from GetFileInformationByHandle - so the
 * layout there is our own, the Linux field order with LLP64 widths
 * (fixed-width instead of long, which stays 32 bits), pinned by the
 * same asserts. */
#if defined(_WIN32)
struct stat {
    unsigned long long st_dev;
    unsigned long long st_ino;
    unsigned long long st_nlink;
    unsigned int st_mode;
    unsigned int st_uid;
    unsigned int st_gid;
    unsigned long long st_rdev;
    long long st_size;
    long long st_blksize;
    long long st_blocks;
    long long st_atime_sec;
    long long st_atime_nsec;
    long long st_mtime_sec;
    long long st_mtime_nsec;
    long long st_ctime_sec;
    long long st_ctime_nsec;
};

_Static_assert(sizeof(struct stat) == 120, "struct stat must match the layout");
_Static_assert(offsetof(struct stat, st_size) == 48,
               "st_size must be at offset 48");
_Static_assert(offsetof(struct stat, st_mode) == 24,
               "st_mode must be at offset 24");
#elif defined(__x86_64__)
struct stat {
    unsigned long st_dev;
    unsigned long st_ino;
    unsigned long st_nlink;
    unsigned int st_mode;
    unsigned int st_uid;
    unsigned int st_gid;
    unsigned int __pad0;
    unsigned long st_rdev;
    long st_size;
    long st_blksize;
    long st_blocks;
    long st_atime_sec;
    long st_atime_nsec;
    long st_mtime_sec;
    long st_mtime_nsec;
    long st_ctime_sec;
    long st_ctime_nsec;
    long __unused[3];
};

_Static_assert(sizeof(struct stat) == 144, "struct stat must match the kernel");
_Static_assert(offsetof(struct stat, st_size) == 48,
               "st_size must be at offset 48");
_Static_assert(offsetof(struct stat, st_mode) == 24,
               "st_mode must be at offset 24");
#elif defined(__aarch64__)
struct stat {
    unsigned long st_dev;
    unsigned long st_ino;
    unsigned int st_mode;
    unsigned int st_nlink;
    unsigned int st_uid;
    unsigned int st_gid;
    unsigned long st_rdev;
    unsigned long __pad1;
    long st_size;
    int st_blksize;
    int __pad2;
    long st_blocks;
    long st_atime_sec;
    long st_atime_nsec;
    long st_mtime_sec;
    long st_mtime_nsec;
    long st_ctime_sec;
    long st_ctime_nsec;
    unsigned int __unused[2];
};

_Static_assert(sizeof(struct stat) == 128, "struct stat must match the kernel");
_Static_assert(offsetof(struct stat, st_size) == 48,
               "st_size must be at offset 48");
_Static_assert(offsetof(struct stat, st_mode) == 16,
               "st_mode must be at offset 16");
#else
#error "libgs_c: unknown architecture for struct stat"
#endif

#define S_IFMT 0170000
#define S_IFREG 0100000
#define S_IFDIR 0040000
#define S_IFLNK 0120000
/* The char-device type names the non-disk handles of the windows
 * layer (design S8 3.5: console and pipe are S_IFCHR there); the value
 * is the shared asm-generic one, so both targets keep the same file
 * type bits. */
#define S_IFCHR 0020000
#define S_ISREG(mode) (((mode) & S_IFMT) == S_IFREG)
#define S_ISDIR(mode) (((mode) & S_IFMT) == S_IFDIR)
#define S_ISLNK(mode) (((mode) & S_IFMT) == S_IFLNK)
#define S_ISCHR(mode) (((mode) & S_IFMT) == S_IFCHR)

int stat(const char *path, struct stat *buf);
int lstat(const char *path, struct stat *buf);
int fstat(int fd, struct stat *buf);
int mkdir(const char *path, mode_t mode);
int fchmod(int fd, mode_t mode);

#endif
