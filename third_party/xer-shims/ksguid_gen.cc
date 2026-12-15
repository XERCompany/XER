// ksguid.lib replacement: xwin's splat drops both the archive and the
// ks.h/ksguid.h headers; the project needs exactly one GUID —
// KSDATAFORMAT_SUBTYPE_IEEE_FLOAT (WASAPI float-format probing).
// GUID layout is ABI-fixed; no sdk headers required.
struct XER_GUID {
    unsigned long  Data1;
    unsigned short Data2;
    unsigned short Data3;
    unsigned char  Data4[8];
};
extern "C" const XER_GUID KSDATAFORMAT_SUBTYPE_IEEE_FLOAT =
    {0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
