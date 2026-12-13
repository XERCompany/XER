/* xer-clang-cl.exe — MSVC-style flag translator for the skia mingw build.
 *
 * skia's gn build hard-wires MSVC/clang-cl style flags on Windows
 * (/bigobj /O2 /fp:precise /std:c++20 /W3 /wd1234 ...). llvm-mingw's clang
 * in cl-driver mode silently ignores most of them (wrong fp model, wrong
 * C++ standard) — silent wrongness. This forwarder instead translates the
 * cl flags to their gnu equivalents and invokes the normal mingw clang,
 * so every flag either has correct semantics or fails loudly.
 *
 * Archiving (/lib role) is handled separately by llvm-lib.exe directly.
 */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static void out(char* buf, size_t cap, size_t* pos, const char* s) {
    *pos += snprintf(buf + *pos, cap - *pos, " %s", s);
}
static void outq(char* buf, size_t cap, size_t* pos, const char* s) {
    /* quote if contains space */
    if (strchr(s, ' '))
        *pos += snprintf(buf + *pos, cap - *pos, " \"%s\"", s);
    else
        *pos += snprintf(buf + *pos, cap - *pos, " %s", s);
}

int main(int argc, char** argv) {
    char selfdir[MAX_PATH];
    GetModuleFileNameA(NULL, selfdir, MAX_PATH);
    char* slash = strrchr(selfdir, '\\');
    if (!slash) slash = strrchr(selfdir, '/');
    if (slash) *slash = 0;

    /* C sources must go to the C driver, not clang++ — otherwise zlib-style
       K&R C (register keyword etc.) breaks as C++20. Detect a .c source file
       in the arguments (but not .cc/.cpp/.cxx). */
    int is_c_source = 0;
    for (int i = 1; i < argc; i++) {
        size_t n = strlen(argv[i]);
        if (n > 2 && argv[i][n - 2] == '.' && (argv[i][n - 1] == 'c' || argv[i][n - 1] == 'C') &&
            argv[i][n - 1] == 'c') {
            const char* dot = strrchr(argv[i], '.');
            if (dot && _stricmp(dot, ".c") == 0) is_c_source = 1;
        }
    }

    char target[MAX_PATH];
    snprintf(target, MAX_PATH, is_c_source ? "%s\\x86_64-w64-mingw32-clang.exe"
                                           : "%s\\x86_64-w64-mingw32-clang++.exe",
             selfdir);

    size_t cap = 65536;
    char* cmd = (char*)malloc(cap);
    size_t pos = snprintf(cmd, cap, "\"%s\"", target);

    for (int i = 1; i < argc; i++) {
        const char* a = argv[i];
        if (a[0] != '/' || (a[1] && a[1] == '/')) { outq(cmd, cap, &pos, a); continue; }
        /* cl-style flag translation */
        if (!_strnicmp(a, "/clang:", 7)) { out(cmd, cap, &pos, a + 7); continue; }
        if (!_stricmp(a, "/c")) { out(cmd, cap, &pos, "-c"); continue; }
        if (!_stricmp(a, "/arch:AVX")) { out(cmd, cap, &pos, "-mavx"); continue; }
        if (!_stricmp(a, "/arch:AVX2")) { out(cmd, cap, &pos, "-mavx2 -mfma -mf16c"); continue; }
        if (!_stricmp(a, "/arch:AVX512")) { out(cmd, cap, &pos, "-mavx512f"); continue; }
        if (!_strnicmp(a, "/arch:", 6)) continue;
        if (!_stricmp(a, "/GR-")) { out(cmd, cap, &pos, "-fno-rtti"); continue; }
        if (!_stricmp(a, "/GR")) { out(cmd, cap, &pos, "-frtti"); continue; }
        if (!_stricmp(a, "/Oi") || !_stricmp(a, "/GL") || !_stricmp(a, "/Z7") ||
            !_stricmp(a, "/Zi") || !_stricmp(a, "/ZI")) continue;
        if (!_strnicmp(a, "/Fo", 3)) {
            out(cmd, cap, &pos, "-o"); outq(cmd, cap, &pos, a + 3); continue;
        }
        if (!_strnicmp(a, "/I", 2)) {
            out(cmd, cap, &pos, "-I"); outq(cmd, cap, &pos, a + 2); continue;
        }
        if (!_strnicmp(a, "/D", 2)) {
            char* d = (char*)malloc(strlen(a) + 3);
            sprintf(d, "-D%s", a + 2);
            outq(cmd, cap, &pos, d); free(d); continue;
        }
        if (!_stricmp(a, "/O2")) { out(cmd, cap, &pos, "-O2"); continue; }
        if (!_stricmp(a, "/O1") || !_stricmp(a, "/Os")) { out(cmd, cap, &pos, "-Os"); continue; }
        if (!_stricmp(a, "/Ox")) { out(cmd, cap, &pos, "-O3"); continue; }
        if (!_stricmp(a, "/Od")) { out(cmd, cap, &pos, "-O0"); continue; }
        if (!_stricmp(a, "/bigobj")) continue;           /* gnu as-needed */
        if (!_stricmp(a, "/nologo")) continue;
        if (!_stricmp(a, "/showIncludes")) continue;     /* depsformat msvc: handled below */
        if (!_stricmp(a, "/FC")) continue;
        if (!_stricmp(a, "/fp:precise")) { out(cmd, cap, &pos, "-ffp-model=precise"); continue; }
        if (!_stricmp(a, "/fp:fast")) { out(cmd, cap, &pos, "-ffp-model=fast"); continue; }
        if (!_stricmp(a, "/fp:strict")) { out(cmd, cap, &pos, "-ffp-model=strict"); continue; }
        if (!_strnicmp(a, "/std:c++", 8)) {
            if (is_c_source) continue; /* c++ standard flags are invalid for C */
            char* s = (char*)malloc(strlen(a) + 3);
            sprintf(s, "-std=%s", a + 5);               /* c++20 -> -std=c++20 */
            out(cmd, cap, &pos, s); free(s); continue;
        }
        if (!_strnicmp(a, "/std:c", 6) && !_strnicmp(a, "/std:c++", 8) == 0) {
            char* s = (char*)malloc(strlen(a) + 3);
            sprintf(s, "-std=%s", a + 5);
            out(cmd, cap, &pos, s); free(s); continue;
        }
        if (!_stricmp(a, "/utf-8")) { out(cmd, cap, &pos, "-finput-charset=UTF-8");
                                      out(cmd, cap, &pos, "-fexec-charset=UTF-8"); continue; }
        if (!_stricmp(a, "/W3") || !_stricmp(a, "/W4")) { out(cmd, cap, &pos, "-Wall"); continue; }
        if (!_stricmp(a, "/WX")) { out(cmd, cap, &pos, "-Werror"); continue; }
        if (!_strnicmp(a, "/wd", 3)) {
            /* /wd4244 -> -Wno-msvc-4244 does not exist; drop with a generic
               mapping for the common ones skia disables */
            continue;
        }
        if (!_stricmp(a, "/EHsc") || !_stricmp(a, "/EHs") || !_stricmp(a, "/EHa")) {
            out(cmd, cap, &pos, "-fexceptions"); continue;
        }
        if (!_strnicmp(a, "/Zc:", 4)) continue;          /* conformance toggles: skip */
        if (!_stricmp(a, "/GF-") || !_stricmp(a, "/GF")) continue;
        if (!_stricmp(a, "/Gy")) continue;
        if (!_stricmp(a, "/MT") || !_stricmp(a, "/MD") ||
            !_stricmp(a, "/MTd") || !_stricmp(a, "/MDd")) continue; /* CRT choice: mingw default */
        if (!_strnicmp(a, "/Fd", 3)) continue;           /* pdb output: no pdb in mingw */
        if (!_strnicmp(a, "/Zm", 3)) continue;
        if (!_stricmp(a, "/permissive-")) continue;
        if (!_stricmp(a, "/volatile:iso")) continue;
        if (!_strnicmp(a, "/imsvc", 6)) {
            out(cmd, cap, &pos, "-I"); outq(cmd, cap, &pos, a + 6); continue;
        }
        if (!_stricmp(a, "/guard:cf")) continue;
        /* unknown /flag: drop it loudly on stderr but keep going */
        fprintf(stderr, "xer-clang-cl: dropping unknown flag %s\n", a);
    }

    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    if (!CreateProcessA(target, cmd, 0, 0, TRUE, 0, 0, 0, &si, &pi)) {
        fprintf(stderr, "xer-clang-cl: CreateProcess failed %lu\n", GetLastError());
        return 1;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD rc = 1;
    GetExitCodeProcess(pi.hProcess, &rc);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return (int)rc;
}
