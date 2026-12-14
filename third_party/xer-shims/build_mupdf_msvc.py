# mupdf full direct-compile driver: compiles core + required thirdparty
# libs with clang-cl and archives everything into mupdf.lib.
import subprocess, os, sys, glob
from concurrent.futures import ThreadPoolExecutor

CLANGCL = r"C:\Users\Administrator\repos\XER\third_party\llvm-project\bin\clang-cl.exe"
LIB = r"C:\Users\Administrator\repos\XER\third_party\llvm-project\bin\llvm-lib.exe"
MP = r"C:\Users\Administrator\repos\XER\third_party\mupdf"
TPD = os.path.join(MP, "thirdparty")
OUT = r"C:\tc\msvc-deps-build\mupdf"
WSDK = r"C:/Users/Administrator/repos/XER/third_party/winsdk"
CRTVER = "14.44.17.14"
SDKV = "10.0.22621"

env = os.environ.copy()
env["INCLUDE"] = ";".join([
    f"{WSDK}/VC/Tools/MSVC/{CRTVER}/include",
    f"{WSDK}/Windows Kits/10/Include/{SDKV}/ucrt",
    f"{WSDK}/Windows Kits/10/Include/{SDKV}/um",
    f"{WSDK}/Windows Kits/10/Include/{SDKV}/shared",
])
env["MSYS2_ARG_CONV_EXCL"] = "*"

INCS = [
    f"/I{MP}/include",
    f"/I{MP}/generated",
    f"/I{MP}/source/fitz",
    f"/I{MP}/source/pdf",
    f"/I{TPD}/freetype/include",
    f"/I{TPD}/harfbuzz/src",
    f"/I{TPD}/jbig2dec",
    f"/I{TPD}/openjpeg/src/lib/openjp2",
    f"/I{TPD}/mujs",
    f"/I{TPD}/lcms2/include",
    f"/I{TPD}/gumbo-parser/src",
    f"/I{TPD}/gumbo-parser/visualc/include",
    f"/I{TPD}/zlib",
    f"/I{TPD}/libjpeg",
    f"/I{TPD}/brotli/c/include",
    f"/I{TPD}/cmark-gfm/src",
    f"/I{TPD}/cmark-gfm/extensions",
]
DEFS = [
    "/DWIN32", "/D_CRT_SECURE_NO_WARNINGS", "/D_CRT_NON_CONFORMING_SWPRINTFS",
    "/DHAVE_STDINT_H", "/DOPJ_STATIC", "/DFT2_BUILD_LIBRARY",
    "/DFZ_ENABLE_JS=0",
]

def ls_c(pattern):
    return sorted(glob.glob(pattern))

def compile_set(name, srcs):
    objdir = os.path.join(OUT, name)
    os.makedirs(objdir, exist_ok=True)
    failed = []
    ok = 0
    def one(src):
        obj = os.path.join(objdir, os.path.basename(src)[:-2] + ".obj")
        if os.path.exists(obj):
            return None
        cmd = [CLANGCL, "/nologo", "/O2", "/MT", "/c", src, "/Fo" + obj] + INCS + DEFS
        r = subprocess.run(cmd, env=env, capture_output=True, text=True)
        if r.returncode != 0 or not os.path.exists(obj):
            return (os.path.basename(src), r.stderr or r.stdout)
        return None
    with ThreadPoolExecutor(max_workers=10) as ex:
        for res in ex.map(one, srcs):
            if res:
                failed.append(res)
            else:
                ok += 1
    print(f"{name}: {ok} ok / {len(failed)} failed", flush=True)
    for f, e in failed[:2]:
        errlines = [l for l in e.splitlines() if "error" in l.lower()][:2]
        print(f"  {f}: {'; '.join(errlines)[:180]}", flush=True)
    return failed

SETS = {
    "fitz": ls_c(os.path.join(MP, "source", "fitz", "*.c")),
    "pdf": ls_c(os.path.join(MP, "source", "pdf", "*.c")),
    "xps": ls_c(os.path.join(MP, "source", "xps", "*.c")),
    "svg": ls_c(os.path.join(MP, "source", "svg", "*.c")),
    "cbz": ls_c(os.path.join(MP, "source", "cbz", "*.c")),
    "html": ls_c(os.path.join(MP, "source", "html", "*.c")),
    "freetype": ls_c(os.path.join(TPD, "freetype", "src", "*", "*.c")),
    "harfbuzz": ls_c(os.path.join(TPD, "harfbuzz", "src", "*.c")),
    "jbig2dec": ls_c(os.path.join(TPD, "jbig2dec", "*.c")),
    "openjpeg": ls_c(os.path.join(TPD, "openjpeg", "src", "lib", "openjp2", "*.c")),
    "lcms2": ls_c(os.path.join(TPD, "lcms2", "src", "*.c")),
    "gumbo": ls_c(os.path.join(TPD, "gumbo-parser", "src", "*.c")),
    "zlib": ls_c(os.path.join(TPD, "zlib", "*.c")),
    "libjpeg": ls_c(os.path.join(TPD, "libjpeg", "*.c")),
    "mujs": ls_c(os.path.join(TPD, "mujs", "*.c")),
    "cmark": ls_c(os.path.join(TPD, "cmark-gfm", "src", "*.c")) + ls_c(os.path.join(TPD, "cmark-gfm", "extensions", "*.c")),
}

only = sys.argv[1:] or None
allfail = {}
for name, srcs in SETS.items():
    if only and name not in only:
        continue
    if not srcs:
        print(f"{name}: NO SOURCES", flush=True)
        continue
    fails = compile_set(name, srcs)
    allfail[name] = len(fails)

print("SUMMARY: " + " ".join(f"{k}={v}" for k, v in allfail.items()), flush=True)
print("MUPDF_COMPILE_DONE", flush=True)
