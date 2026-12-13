/* clang-cl.exe / lld-link.exe forwarder for the skia mingw toolchain shim.
 *
 * argv0-dependent behavior:
 *  - invoked as clang-cl.exe: prepends --driver-mode=cl and forwards to the
 *    real x86_64-w64-mingw32-clang++.exe (sibling in the same bin dir).
 *    This gives MSVC-style flag parsing with the mingw target triple, i.e.
 *    itanium-ABI COFF objects that link into an llvm-mingw build.
 *  - invoked as lld-link.exe with /lib present: forwards to llvm-lib.exe
 *    with the /lib flag stripped (llvm-lib is already the lib.exe-compatible
 *    archiver). Otherwise forwards to ld.lld.exe with -flavor link.
 *
 * All other arguments are forwarded verbatim, quoted for CreateProcess.
 */
#include <windows.h>
#include <stdio.h>
#include <string.h>

static void die(const char* what) {
    fprintf(stderr, "clfwd: %s failed (error %lu)\n", what, GetLastError());
    exit(1);
}

int main(int argc, char** argv) {
    char selfdir[MAX_PATH];
    GetModuleFileNameA(NULL, selfdir, MAX_PATH);
    char* slash = strrchr(selfdir, '\\');
    if (!slash) slash = strrchr(selfdir, '/');
    if (slash) *slash = 0;

    char self[MAX_PATH];
    GetModuleFileNameA(NULL, self, MAX_PATH);
    char* base = strrchr(self, '\\');
    if (!base) base = strrchr(self, '/');
    base = base ? base + 1 : self;

    int is_lib_mode = 0;
    char target[MAX_PATH];
    const char* extra = 0;
    if (strstr(base, "lld-link")) {
        int has_lib = 0;
        for (int i = 1; i < argc; i++)
            if (_stricmp(argv[i], "/lib") == 0) has_lib = 1;
        if (has_lib) {
            snprintf(target, MAX_PATH, "%s\\llvm-lib.exe", selfdir);
            is_lib_mode = 1;
        } else {
            snprintf(target, MAX_PATH, "%s\\ld.lld.exe", selfdir);
            extra = "-flavor";
        }
    } else {
        snprintf(target, MAX_PATH, "%s\\x86_64-w64-mingw32-clang++.exe", selfdir);
        extra = "--driver-mode=cl";
    }

    /* Build the command line: "target" [extra [flavor]] arg1 arg2 ... */
    size_t cap = 32768;
    char* cmd = (char*)malloc(cap);
    size_t pos = 0;
    pos += snprintf(cmd + pos, cap - pos, "\"%s\"", target);
    if (extra) pos += snprintf(cmd + pos, cap - pos, " %s", extra);
    if (extra && strcmp(extra, "-flavor") == 0)
        pos += snprintf(cmd + pos, cap - pos, " link");
    for (int i = 1; i < argc; i++) {
        if (is_lib_mode && _stricmp(argv[i], "/lib") == 0) continue;
        int needs_quote = strchr(argv[i], ' ') != 0;
        pos += snprintf(cmd + pos, cap - pos, needs_quote ? " \"%s\"" : " %s",
                        argv[i]);
    }

    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    if (!CreateProcessA(target, cmd, 0, 0, TRUE, 0, 0, 0, &si, &pi))
        die("CreateProcess");
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD rc = 1;
    GetExitCodeProcess(pi.hProcess, &rc);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return (int)rc;
}
