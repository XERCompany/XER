/* Minimal win32 unistd.h shim for the XER clang-cl/xwin dependency builds.
 * Maps the small posix surface that dependency sources actually use onto the
 * UCRT io.h equivalents. NOT a general unix compatibility layer: no fork,
 * no pipes, no sockets, no sysconf beyond what is listed. */
#pragma once

#include <io.h>
#include <process.h>
#include <stdlib.h>
#include <direct.h>
#include <stdio.h>
#include <stdarg.h>
#include <sys/stat.h>

#ifndef S_IRUSR
#define S_IRUSR _S_IREAD
#define S_IWUSR _S_IWRITE
#define S_IXUSR _S_IEXEC
#define S_IRWXU (_S_IREAD | _S_IWRITE | _S_IEXEC)
#define S_IRGRP _S_IREAD
#define S_IWGRP _S_IWRITE
#define S_IXGRP _S_IEXEC
#define S_IRWXG (_S_IREAD | _S_IWRITE | _S_IEXEC)
#define S_IROTH _S_IREAD
#define S_IWOTH _S_IWRITE
#define S_IXOTH _S_IEXEC
#define S_IRWXO (_S_IREAD | _S_IWRITE | _S_IEXEC)
#endif

/* gnu asprintf/vasprintf — needed by several dependency sources; implemented
 * over the UCRT vsnprintf two-pass sizing. */
static __inline int vasprintf(char **out, const char *fmt, va_list ap)
{
    va_list ap2;
    int len;
    va_copy(ap2, ap);
    len = _vscprintf(fmt, ap2);
    va_end(ap2);
    if (len < 0) return -1;
    *out = (char *)malloc((size_t)len + 1);
    if (!*out) return -1;
    return vsnprintf(*out, (size_t)len + 1, fmt, ap);
}
static __inline int asprintf(char **out, const char *fmt, ...)
{
    va_list ap;
    int ret;
    va_start(ap, fmt);
    ret = vasprintf(out, fmt, ap);
    va_end(ap);
    return ret;
}
#include <BaseTsd.h>

typedef SSIZE_T ssize_t;

#ifndef XER_UNISTD_SHIM
#define XER_UNISTD_SHIM

/* UCRT exposes the underscore variants; the deprecated non-underscore posix
 * names exist in io.h as well, so only the missing pieces are mapped here. */
typedef unsigned int useconds_t;

/* posix mkdir takes a mode argument that win32 does not use; the shim keeps
 * source compatibility only — no permission semantics exist here. */
static __inline int xer_posix_mkdir2(const char *path, int mode)
{
    (void)mode;
    return _mkdir(path);
}
#ifndef mkdir
#define mkdir(path, mode) xer_posix_mkdir2((path), (mode))
#endif

static __inline int usleep(useconds_t usec)
{
    /* Sleep takes milliseconds; round up so a microsecond nap still yields. */
    unsigned long ms = (unsigned long)((usec + 999) / 1000);
    extern __declspec(dllimport) void __stdcall Sleep(unsigned long);
    Sleep(ms);
    return 0;
}

#ifndef F_OK
#define F_OK 0
#define W_OK 2
#define R_OK 4
#define X_OK 1 /* not meaningful on win32, defined for source compat only */
#endif

#endif /* XER_UNISTD_SHIM */
