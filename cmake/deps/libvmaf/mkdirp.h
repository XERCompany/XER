/* portable mkdirp replacement — posix original uses mode_t/unistd which do
   not exist on windows; the mode is advisory on every platform. */
#ifndef MKDIRP
#define MKDIRP

#ifdef _WIN32
typedef int xer_mkdirp_mode_t;
#else
#include <sys/types.h>
#include <sys/stat.h>
typedef mode_t xer_mkdirp_mode_t;
#endif

int mkdirp(const char *, xer_mkdirp_mode_t);

#endif
