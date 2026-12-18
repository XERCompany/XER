#pragma once
#include <wchar.h>
/* jxrlib defines this byte-swap helper in strcodec.c on non-Windows targets
   but calls it from decoder translation units without a prototype. */
unsigned int _byteswap_ulong(unsigned int bits);
