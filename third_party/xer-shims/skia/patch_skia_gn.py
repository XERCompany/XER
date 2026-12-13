import io, os, sys

SKIA = r"C:\Users\Administrator\repos\XER\third_party\skia"

def edit(path, pairs):
    fp = os.path.join(SKIA, path)
    s = io.open(fp, encoding="utf-8").read()
    for old, new in pairs:
        if old not in s:
            print("MISS:", path, old[:60].replace("\n", "|"))
            return False
        s = s.replace(old, new, 1)
    io.open(fp, "w", encoding="utf-8", newline="\n").write(s)
    print("OK:", path)
    return True

# 1. BUILDCONFIG.gn: declare skia_mingw, skip MSVC discovery when set
edit("gn/BUILDCONFIG.gn", [
    ('  clang_win = ""\n  clang_win_version = ""',
     '  clang_win = ""\n  clang_win_version = ""\n\n'
     '  # XER: build with llvm-mingw clang in cl-driver mode instead of\n'
     '  # MSVC/clang-cl + MSVC SDK headers. Skips all win_vc/win_sdk\n'
     '  # discovery and MSVC header injection; objects use the itanium ABI.\n'
     '  skia_mingw = false'),
    ('if (target_os == "win") {\n  # By default we look for 2017',
     'if (target_os == "win" && !skia_mingw) {\n  # By default we look for 2017'),
    ('if (target_os == "win") {\n  if (win_toolchain_version == "") {',
     'if (target_os == "win" && !skia_mingw) {\n  if (win_toolchain_version == "") {'),
])

# 2. gn/skia/BUILD.gn: skip MSVC header/lib injection when skia_mingw
edit("gn/skia/BUILD.gn", [
    ("    _include_dirs = [\n"
     '      "$win_vc/Tools/MSVC/$win_toolchain_version/include",',
     "    _include_dirs = []\n"
     "    _lib_dirs = []\n"
     "    if (!skia_mingw) {\n"
     "    _include_dirs = [\n"
     '      "$win_vc/Tools/MSVC/$win_toolchain_version/include",'),
    ("    lib_dirs = [\n"
     '      "$win_sdk/Lib/$win_sdk_version/ucrt/$current_cpu",\n'
     '      "$win_sdk/Lib/$win_sdk_version/um/$current_cpu",\n'
     '      "$win_vc/Tools/MSVC/$win_toolchain_version/lib/$current_cpu",\n'
     "    ]",
     "    _lib_dirs = [\n"
     '      "$win_sdk/Lib/$win_sdk_version/ucrt/$current_cpu",\n'
     '      "$win_sdk/Lib/$win_sdk_version/um/$current_cpu",\n'
     '      "$win_vc/Tools/MSVC/$win_toolchain_version/lib/$current_cpu",\n'
     "    ]\n"
     "    }\n"
     "    lib_dirs = _lib_dirs"),
])
