#pragma once
/* mingw-w64 has no alloca.h; clang provides __builtin_alloca.
   shimmed for pthreadpool-family sources. */
#include <malloc.h>
#ifndef alloca
#define alloca(s) __builtin_alloca(s)
#endif
