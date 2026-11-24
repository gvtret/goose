#include <stdlib.h>

#include <string.h>
#include <unistd.h>

extern char **environ;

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
