
/* XER clang-cl/UCRT compat: the bundled win32 shim never defined struct
   timeval nor gettimeofday; decoder.c uses both unguarded. */
#ifndef XER_DVDNAV_SYSTIME_COMPAT
#define XER_DVDNAV_SYSTIME_COMPAT
#ifndef _TIMEVAL_DEFINED
#define _TIMEVAL_DEFINED
struct timeval {
    long tv_sec;
    long tv_usec;
};
#endif
static __inline int gettimeofday(struct timeval* tp, void* tz) {
    (void)tz;
    if (tp) {
        struct timespec ts;
        timespec_get(&ts, TIME_UTC);
        tp->tv_sec = (long)ts.tv_sec;
        tp->tv_usec = (long)(ts.tv_nsec / 1000);
    }
    return 0;
}
#endif
