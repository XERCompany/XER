/* portable mkdirp replacement — recursive mkdir with errno semantics the
   callers expect (EEXIST is success). */
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#define xer_mkdir_one(p) _mkdir(p)
#else
#include <sys/stat.h>
#include <unistd.h>
#define xer_mkdir_one(p) mkdir((p), 0777)
#endif

#include "mkdirp.h"

int mkdirp(const char *path, xer_mkdirp_mode_t mode)
{
    char *copy, *p;
    (void)mode;
    if (!path) return -1;
    copy = strdup(path);
    if (!copy) return -1;
    for (p = copy + 1; *p; p++) {
        if (*p == '/' || *p == '\\') {
            char c = *p;
            *p = '\0';
            if (xer_mkdir_one(copy) != 0 && errno != EEXIST) {
                free(copy);
                return -1;
            }
            *p = c;
        }
    }
    if (xer_mkdir_one(copy) != 0 && errno != EEXIST) {
        free(copy);
        return -1;
    }
    free(copy);
    return 0;
}
