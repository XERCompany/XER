import subprocess, os, glob
CLANGCL = r"C:\Users\Administrator\repos\XER\third_party\llvm-project\bin\clang-cl.exe"
LIB = r"C:\Users\Administrator\repos\XER\third_party\llvm-project\bin\llvm-lib.exe"
WSDK = "C:/Users/Administrator/repos/XER/third_party/winsdk"
SRC = r"C:\Users\Administrator\repos\XER\third_party\zstd\lib"
OUT = r"C:\tc\msvc-deps-build\zstd-direct"
os.makedirs(OUT, exist_ok=True)
srcs = []
for sub in ("common", "compress", "decompress", "dictBuilder"):
    srcs += glob.glob(os.path.join(SRC, sub, "*.c"))
srcs = [s for s in srcs if not s.endswith('.S')]
objs = []
INC = os.path.join(SRC, "common")
for s in srcs:
    rel = os.path.relpath(s, SRC).replace('\\', '_').replace('/', '_') + '.obj'
    o = os.path.join(OUT, rel)
    if not os.path.exists(o):
        r = subprocess.run([CLANGCL, "--target=x86_64-pc-windows-msvc", "/nologo", "-c", s, "-o", o,
            "/winsysroot", WSDK, "/O2", "/MT",
            "/DXXH_NAMESPACE=ZSTD_", "/DZSTD_MULTITHREAD", "/D_CRT_SECURE_NO_WARNINGS",
            "/DZSTD_LEGACY_SUPPORT=0", "/I", INC, "/I", SRC],
            capture_output=True, text=True)
        if r.returncode != 0:
            print("FAIL", os.path.basename(s), (r.stderr + r.stdout)[:200])
            raise SystemExit(1)
    objs.append(o)
lib = os.path.join(OUT, "zstd_static.lib")
if os.path.exists(lib):
    os.remove(lib)
r = subprocess.run([LIB, "/out:" + lib] + objs, capture_output=True, text=True)
print("lib rc", r.returncode, len(objs), "objs")
if r.returncode == 0:
    import shutil
    PFX = r"C:\tc\msvc-prefix"
    for name in ("zstd_static.lib", "zstd.lib"):
        shutil.copy2(lib, os.path.join(PFX, "lib", name))
    print("installed")
