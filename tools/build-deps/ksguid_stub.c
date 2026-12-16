/* ksguid_stub.c — xwin ships ksguid.h but not ksguid.lib. ksguid.h sets
 * INITGUID and overrides DEFINE_GUIDEX so that every DEFINE_GUIDSTRUCT
 * in ks.h/ksmedia.h emits an initialized GUID object; a C TU containing
 * just these headers is exactly what the real SDK lib archives. */
#include <ksguid.h>
#include <windows.h>
#include <mmreg.h>
#include <ks.h>
#include <ksmedia.h>
