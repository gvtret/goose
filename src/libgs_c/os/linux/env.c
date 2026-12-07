#include <stdlib.h>

#include <errno.h>
#include <string.h>
#include <unistd.h>

extern char **environ;

static char **env_array;

/* S7 surface: setenv and unsetenv sit atop the existing environ
 * array.  We keep env_array as the most recently malloc'ated copy
 * so that we free the old array when it is replaced.  The initial
 * environ is the inherited envp from the process start-up and lives
 * on the caller's stack; we never free that. */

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
    if (found >= 0) {
        /* replace the pointer in the existing array; leak the old string,
         * consistent with the documented behaviour (the old pointer may
         * belong to the inherited envp). */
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
    if (!environ) {
        return 0;
    }
    size_t nlen = strlen(name);
    size_t write = 0;
    /* compact the array in place; if environ is the original envp from
     * start-up we modify it – that is the documented and expected behaviour. */
    for (size_t read = 0; environ[read]; read++) {
        if (!strncmp(environ[read], name, nlen) && environ[read][nlen] == '=') {
            /* drop this entry */
            /* The removed string is intentionally NOT freed: it may be
             * a pointer into the inherited envp (kernel start-up stack),
             * which we cannot reliably identify as ours.  The leak is
             * bounded by the number of setenv/unsetenv modifications,
             * matching musl's behaviour. */
            continue;
        }
        environ[write++] = environ[read];
    }
    environ[write] = NULL;
    return 0;
}
