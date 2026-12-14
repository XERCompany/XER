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
    f"/I{TPD}/harfbuzz/src/hb-ucdn",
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
    "/DFZ_ENABLE_JS=0", "/DFZ_ENABLE_JBIG2DEC=1",
    "/DHAVE_UCDN", "/DHB_NO_PRAGMA_GCC_DIAGNOSTIC_ERROR", "/DHB_NO_MT", "/DHAVE_FREETYPE",
]

def ls_c(pattern):
    return sorted(glob.glob(pattern))

INCS_CMARK = [f"/I{TPD}/cmark-gfm/src", f"/I{TPD}/cmark-gfm/extensions"] + [
    x for x in [] ]

def compile_set(name, srcs):
    objdir = os.path.join(OUT, name)
    os.makedirs(objdir, exist_ok=True)
    failed = []
    ok = 0
    def one(src):
        obj = os.path.join(objdir, os.path.basename(src)[:-2] + ".obj")
        if os.path.exists(obj):
            return None
        incs = INCS
        if name == "cmark":
            # cmark's private <parser.h>/<utf8.h>/<render.h> must win
            # over same-named headers in gumbo/harfbuzz.
            incs = [f"/I{TPD}/cmark-gfm/src", f"/I{TPD}/cmark-gfm/extensions"] + INCS
        cmd = [CLANGCL, "/nologo", "/O2", "/MT", "-msse4.1", "/c", src, "/Fo" + obj] + incs + DEFS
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
    "fitz": [s for s in ls_c(os.path.join(MP, "source", "fitz", "*.c")) if os.path.basename(s) not in ("output-docx.c","output-pdfocr.c")],
    "pdf": ls_c(os.path.join(MP, "source", "pdf", "*.c")),
    "xps": ls_c(os.path.join(MP, "source", "xps", "*.c")),
    "svg": ls_c(os.path.join(MP, "source", "svg", "*.c")),
    "cbz": ls_c(os.path.join(MP, "source", "cbz", "*.c")),
    "html": ls_c(os.path.join(MP, "source", "html", "*.c")),
    "freetype": [s for s in [os.path.join(TPD,"freetype","src","base","ftbase.c"),os.path.join(TPD,"freetype","src","base","ftbbox.c"),os.path.join(TPD,"freetype","src","base","ftbdf.c"),os.path.join(TPD,"freetype","src","base","ftbitmap.c"),os.path.join(TPD,"freetype","src","base","ftcid.c"),os.path.join(TPD,"freetype","src","base","ftdebug.c"),os.path.join(TPD,"freetype","src","base","ftfstype.c"),os.path.join(TPD,"freetype","src","base","ftgasp.c"),os.path.join(TPD,"freetype","src","base","ftglyph.c"),os.path.join(TPD,"freetype","src","base","ftgxval.c"),os.path.join(TPD,"freetype","src","base","ftinit.c"),os.path.join(TPD,"freetype","src","base","ftmm.c"),os.path.join(TPD,"freetype","src","base","ftpatent.c"),os.path.join(TPD,"freetype","src","base","ftpfr.c"),os.path.join(TPD,"freetype","src","base","ftstroke.c"),os.path.join(TPD,"freetype","src","base","ftsynth.c"),os.path.join(TPD,"freetype","src","base","ftsystem.c"),os.path.join(TPD,"freetype","src","base","fttype1.c"),os.path.join(TPD,"freetype","src","base","ftwinfnt.c"),os.path.join(TPD,"freetype","src","autofit","autofit.c"),os.path.join(TPD,"freetype","src","bdf","bdf.c"),os.path.join(TPD,"freetype","src","cache","ftcache.c"),os.path.join(TPD,"freetype","src","cff","cff.c"),os.path.join(TPD,"freetype","src","cid","type1cid.c"),os.path.join(TPD,"freetype","src","gzip","ftgzip.c"),os.path.join(TPD,"freetype","src","lzw","ftlzw.c"),os.path.join(TPD,"freetype","src","bzip2","ftbzip2.c"),os.path.join(TPD,"freetype","src","pcf","pcf.c"),os.path.join(TPD,"freetype","src","pfr","pfr.c"),os.path.join(TPD,"freetype","src","psaux","psaux.c"),os.path.join(TPD,"freetype","src","pshinter","pshinter.c"),os.path.join(TPD,"freetype","src","psnames","psnames.c"),os.path.join(TPD,"freetype","src","raster","raster.c"),os.path.join(TPD,"freetype","src","sfnt","sfnt.c"),os.path.join(TPD,"freetype","src","smooth","smooth.c"),os.path.join(TPD,"freetype","src","truetype","truetype.c"),os.path.join(TPD,"freetype","src","type1","type1.c"),os.path.join(TPD,"freetype","src","type42","type42.c"),os.path.join(TPD,"freetype","src","winfonts","winfnt.c")] if os.path.exists(s)],
    "harfbuzz": [s for s in sorted(glob.glob(os.path.join(TPD, "harfbuzz", "src", "*.cc"))) if not os.path.basename(s).startswith((
        "hb-coretext", "hb-directwrite", "hb-uniscribe", "hb-gdi",
        "hb-glib", "hb-gobject", "hb-graphite2", "hb-icu",
        "test-", "dump-")) and os.path.basename(s) not in ("main.cc", "test.cc")],
    "jbig2dec": [s for s in ls_c(os.path.join(TPD, "jbig2dec", "*.c")) if os.path.basename(s) not in ("jbig2_image_png.c","jbig2dec.c","getopt.c","getopt1.c","sha1.c","test_jbig2dec.py","pbm2png.c")],
    "openjpeg": [s for s in ls_c(os.path.join(TPD, "openjpeg", "src", "lib", "openjp2", "*.c")) if os.path.basename(s) not in ("bench_dwt.c","test_sparse_array.c","t1_generate_luts.c","opj_mkelement.c","cidx_manager.c","phix_manager.c","ppix_manager.c","thix_manager.c","tpix_manager.c")],
    "lcms2": ls_c(os.path.join(TPD, "lcms2", "src", "*.c")),
    "gumbo": ls_c(os.path.join(TPD, "gumbo-parser", "src", "*.c")),
    "zlib": ls_c(os.path.join(TPD, "zlib", "*.c")),
    "libjpeg": [s for s in ls_c(os.path.join(TPD, "libjpeg", "*.c")) if os.path.basename(s) not in ("cjpeg.c","djpeg.c","jpegtran.c","rdjpgcom.c","wrjpgcom.c","cdjpeg.c","rdcolmap.c","rdbmp.c","rdgif.c","rdppm.c","rdrle.c","rdswitch.c","rdtarga.c","wrbmp.c","wrgif.c","wrppm.c","wrrle.c","wrtarga.c","ckconfig.c","example.c","jmemdos.c","jmemdosa.asm","ansi2knr.c","jmemmac.c","jmemname.c")],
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
