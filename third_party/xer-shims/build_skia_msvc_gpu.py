# skia MSVC-toolchain build driver — clang-cl + xwin sysroot.
# Adapts the verified mingw choreography (xer-shims/skia/build.py) to the
# pure llvm-project toolchain: no flag forwarders needed, real clang-cl
# consumes gn's MSVC-style commands natively.
import os, subprocess, sys, shutil

REPO = r"C:\Users\Administrator\repos\XER"
SKIA = os.path.join(REPO, "third_party", "skia")
LLVM = os.path.join(REPO, "third_party", "llvm-project")
WSDK = os.path.join(REPO, "third_party", "winsdk")
PFX = r"C:\tc\msvc-prefix"
OUT = os.path.join(SKIA, "out", "msvc-gpu")
CRTVER = "14.44.17.14"
SDKV = "10.0.22621"

def posix(p):
    return p.replace("\\", "/")

llvm_posix = posix(LLVM)
wsdk_posix = posix(WSDK)

env = os.environ.copy()
env["PATH"] = os.path.join(LLVM, "bin") + ";" + "C:/tc/python3-shim" + ";" + os.environ.get("PATH", "")
env["MSYS2_ARG_CONV_EXCL"] = "*"

args = (
    'clang_win="%s" '
    'win_vc="%s/VC" win_toolchain_version="%s" '
    'win_sdk="%s/Windows Kits/10" win_sdk_version="%s" '
    'skia_use_partition_alloc=false skia_enable_fontmgr_win=false '
    'skia_use_system_libpng=false skia_use_system_zlib=false '
    'skia_use_system_libjpeg_turbo=false skia_use_system_libwebp=false '
    'is_debug=false is_official_build=true '
    'skia_use_direct3d=true skia_enable_pdf=false skia_enable_tools=false '
    'skia_use_fontconfig=false skia_use_piex=false '
    'skia_enable_skottie=false skia_enable_svg=false skia_use_expat=false '
    'extra_cflags=["-fms-extensions"] '
    'extra_cflags_cc=["-fms-extensions"]'
    % (llvm_posix, wsdk_posix, CRTVER, wsdk_posix, SDKV)
)

print("gn gen ...", flush=True)
if os.path.exists(os.path.join(OUT, "build.ninja")):
    print("build.ninja exists, reusing", flush=True)
else:
    r = subprocess.run(
        [os.path.join(SKIA, "bin", "gn.exe"), "gen", "out/msvc-gpu", "--args=" + args],
        env=env, cwd=SKIA, capture_output=True, text=True)
    print((r.stdout + r.stderr)[-600:], flush=True)
    if r.returncode != 0:
        print("GN_GEN_FAIL", flush=True)
        sys.exit(1)
print("GN_OK", flush=True)
