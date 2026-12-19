/* xer win32 pthread subset shim — implements just enough of the pthreads
   api for unix-oriented dependency sources (libvmaf et al) on top of
   windows primitives. static-inline header-only: no extra archive.
   mutex   -> CRITICAL_SECTION
   cond    -> CONDITION_VARIABLE
   thread  -> CreateThread with an argument-carrying thunk
   NOT a general pthreads implementation: no signals, no keys, no attr
   semantics, no cancellation, no rwlock. */
#ifndef XER_WIN32_PTHREAD_SHIM_H
#define XER_WIN32_PTHREAD_SHIM_H

#include <windows.h>
#include <stdlib.h>
#include <errno.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef CRITICAL_SECTION pthread_mutex_t;
typedef CONDITION_VARIABLE pthread_cond_t;
typedef HANDLE pthread_t;
typedef int pthread_mutexattr_t;
typedef int pthread_condattr_t;
typedef int pthread_attr_t;

#define PTHREAD_MUTEX_INITIALIZER {(void*)0}
/* CRITICAL_SECTION cannot be statically initialized portably — users of the
   initializer pattern do not exist in the ports this shim serves; if one
   appears, switch the user to pthread_mutex_init. */

static inline int pthread_mutex_init(pthread_mutex_t *m, const pthread_mutexattr_t *a)
{ (void)a; InitializeCriticalSection(m); return 0; }
static inline int pthread_mutex_destroy(pthread_mutex_t *m)
{ DeleteCriticalSection(m); return 0; }
static inline int pthread_mutex_lock(pthread_mutex_t *m)
{ EnterCriticalSection(m); return 0; }
static inline int pthread_mutex_unlock(pthread_mutex_t *m)
{ LeaveCriticalSection(m); return 0; }
static inline int pthread_mutex_trylock(pthread_mutex_t *m)
{ return TryEnterCriticalSection(m) ? 0 : EBUSY; }

static inline int pthread_cond_init(pthread_cond_t *c, const pthread_condattr_t *a)
{ (void)a; InitializeConditionVariable(c); return 0; }
static inline int pthread_cond_destroy(pthread_cond_t *c)
{ (void)c; return 0; }
static inline int pthread_cond_signal(pthread_cond_t *c)
{ WakeConditionVariable(c); return 0; }
static inline int pthread_cond_broadcast(pthread_cond_t *c)
{ WakeAllConditionVariable(c); return 0; }
static inline int pthread_cond_wait(pthread_cond_t *c, pthread_mutex_t *m)
{ return SleepConditionVariableCS(c, m, INFINITE) ? 0 : EINVAL; }

typedef void *(*pthread_start_routine_t)(void *);

typedef struct xer_pthread_thunk {
    pthread_start_routine_t fn;
    void *arg;
} xer_pthread_thunk;

static DWORD WINAPI xer_pthread_thunk_proc(LPVOID lp)
{
    xer_pthread_thunk *t = (xer_pthread_thunk *)lp;
    pthread_start_routine_t fn = t->fn;
    void *arg = t->arg;
    free(t);
    fn(arg);
    return 0;
}

static inline int pthread_create(pthread_t *t, const pthread_attr_t *attr,
                                 pthread_start_routine_t fn, void *arg)
{
    xer_pthread_thunk *th;
    HANDLE h;
    (void)attr;
    th = (xer_pthread_thunk *)malloc(sizeof(*th));
    if (!th) return ENOMEM;
    th->fn = fn;
    th->arg = arg;
    h = CreateThread(NULL, 0, xer_pthread_thunk_proc, th, 0, NULL);
    if (!h) { free(th); return EAGAIN; }
    *t = h;
    return 0;
}

static inline int pthread_detach(pthread_t t)
{ return CloseHandle(t) ? 0 : EINVAL; }

static inline int pthread_join(pthread_t t, void **res)
{
    (void)res;
    if (WaitForSingleObject(t, INFINITE) != WAIT_OBJECT_0) return EINVAL;
    CloseHandle(t);
    return 0;
}

static inline pthread_t pthread_self(void)
{ return GetCurrentThread(); }

#ifdef __cplusplus
}
#endif

#endif /* XER_WIN32_PTHREAD_SHIM_H */
