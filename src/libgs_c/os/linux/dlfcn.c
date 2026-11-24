#include <dlfcn.h>

#include <errno.h>

/* Freestanding programs do not load shared libraries; the runtime's
 * dynamic-extern path gets a clean failure instead of a link error. */

void *dlopen(const char *path, int mode) {
    (void)path;
    (void)mode;
    errno = ENOSYS;
    return 0;
}

void *dlsym(void *handle, const char *name) {
    (void)handle;
    (void)name;
    errno = ENOSYS;
    return 0;
}

char *dlerror(void) {
    return (char *)"dynamic loading is not available";
}

int dlclose(void *handle) {
    (void)handle;
    errno = ENOSYS;
    return -1;
}
