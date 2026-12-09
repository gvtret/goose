/* The environment of the x86_64-windows target (design S8 3.1):
 * getenv/setenv/unsetenv/environ. The public UTF-8 vector is rebuilt
 * once from GetEnvironmentStringsW at start-up (core/start.c calls
 * gs_win_env_init) and by every setenv that appends;
 * SetEnvironmentVariableW keeps the process environment itself in
 * sync. The array semantics - overwrite, EINVAL on a name carrying
 * '=', bounded leak of replaced strings - are ported from
 * os/linux/env.c, whose commentary this file follows.
 */
#include <win/win_base.h>
#include <win/win_conv.h>

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

extern char **environ; /* defined in core/start.c (task 4 windows branch) */

static char **env_array;

void gs_win_env_init(void) {
    if (environ) {
        return;
    }
    WCHAR *block = GetEnvironmentStringsW();
    if (!block) {
        return; /* environ stays NULL; getenv then answers NULL */
    }
    /* The block is a series of NUL-terminated UTF-16 strings with a
     * trailing empty string marking the end. */
    int count = 0;
    for (const WCHAR *p = block; *p; ) {
        while (*p) p++;
        p++;
        count++;
    }
    char **vec = (char **)malloc(((size_t)count + 1) * sizeof *vec);
    if (!vec) {
        FreeEnvironmentStringsW(block);
        return;
    }
    int used = 0;
    for (const WCHAR *p = block; *p; ) {
        int chars = 0;
        while (p[chars]) chars++;
        int need = WideCharToMultiByte(CP_UTF8, 0, p, chars, 0, 0, 0, 0);
        char *s = 0;
        if (need > 0) {
            s = (char *)malloc((size_t)need + 1);
            if (s) {
                int got = WideCharToMultiByte(CP_UTF8, 0, p, chars, s,
                                              need, 0, 0);
                if (got > 0) {
                    s[got] = 0;
                } else {
                    free(s);
                    s = 0;
                }
            }
        }
        if (s) {
            vec[used++] = s;
        }
        /* An entry that refuses to convert is dropped: the vector
         * stays NULL-terminated and UTF-8 clean. */
        p += chars + 1;
    }
    vec[used] = 0;
    FreeEnvironmentStringsW(block);
    environ = vec;
    env_array = vec;
}

char *getenv(const char *name) {
    if (!environ || !name) {
        return 0;
    }
    size_t len = strlen(name);
    for (char **entry = environ; *entry; entry++) {
        if (!strncmp(*entry, name, len) && (*entry)[len] == '=') {
            return *entry + len + 1;
        }
    }
    return 0;
}

int setenv(const char *name, const char *value, int overwrite) {
    if (!name || !*name || strchr(name, '=') || !value) {
        errno = EINVAL;
        return -1;
    }
    size_t nlen = strlen(name);
    size_t vlen = strlen(value);
    /* find existing entry, or -1 if not present */
    size_t count = 0;
    int found = -1;
    if (environ) {
        for (char **e = environ; *e; e++, count++) {
            if (!strncmp(*e, name, nlen) && (*e)[nlen] == '=') {
                found = (int)count;
                break;
            }
        }
    }
    if (found >= 0 && !overwrite) {
        /* entry already exists and overwrite==0 => success, leave it */
        return 0;
    }
    /* build a new string "name=value\0" */
    char *entry = (char *)malloc(nlen + vlen + 2);
    if (!entry) {
        errno = ENOMEM;
        return -1;
    }
    memcpy(entry, name, nlen);
    entry[nlen] = '=';
    memcpy(entry + nlen + 1, value, vlen + 1); /* includes NUL */
    /* The process environment follows the vector (design 3.1), even
     * when the vector update below cannot allocate: SetEnvironmentW
     * never fails on a valid UTF-8 pair, and a failure leaves the
     * process env stale rather than the vector - the vector is what
     * getenv serves. */
    {
        WCHAR wname[512];
        WCHAR wvalue[2048];
        if (gs_win_utf8_path(name, wname, 512) > 0 &&
            gs_win_utf8_to_utf16(value, -1, wvalue, 2048) > 0) {
            SetEnvironmentVariableW(wname, wvalue);
        }
    }
    if (found >= 0) {
        /* replace the pointer in the existing array; leak the old
         * string, consistent with the documented behaviour (the old
         * pointer may belong to the start-up block). */
        environ[found] = entry;
        return 0;
    }
    /* append: rebuild the array */
    char **newenv = (char **)malloc((count + 2) * sizeof *newenv);
    if (!newenv) {
        free(entry);
        errno = ENOMEM;
        return -1;
    }
    if (environ) {
        memcpy(newenv, environ, count * sizeof *newenv);
    }
    newenv[count] = entry;
    newenv[count + 1] = NULL;
    /* free the old array only if it was our most-recent allocation */
    if (environ == env_array) {
        free(environ);
    }
    environ = newenv;
    env_array = newenv;
    return 0;
}

int unsetenv(const char *name) {
    if (!name || !*name || strchr(name, '=')) {
        errno = EINVAL;
        return -1;
    }
    {
        WCHAR wname[512];
        if (gs_win_utf8_path(name, wname, 512) > 0) {
            SetEnvironmentVariableW(wname, 0);
        }
    }
    if (!environ) {
        return 0;
    }
    size_t nlen = strlen(name);
    size_t write = 0;
    /* compact the array in place; the removed string is intentionally
     * NOT freed, matching os/linux/env.c and musl behaviour (bounded
     * leak by the number of modifications). */
    for (size_t read = 0; environ[read]; read++) {
        if (!strncmp(environ[read], name, nlen) &&
            environ[read][nlen] == '=') {
            continue;
        }
        environ[write++] = environ[read];
    }
    environ[write] = NULL;
    return 0;
}
