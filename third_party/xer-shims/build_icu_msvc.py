import subprocess, os, sys, glob
from concurrent.futures import ThreadPoolExecutor

CLANGCL = r"C:\Users\Administrator\repos\XER\third_party\llvm-project\bin\clang-cl.exe"
LIB = r"C:\Users\Administrator\repos\XER\third_party\llvm-project\bin\llvm-lib.exe"
SRC = r"C:\Users\Administrator\repos\XER\third_party\icu\icu4c\source"
PFX = r"C:\tc\msvc-prefix"
OUT = r"C:\tc\msvc-deps-build\icu"

WSDK = r"C:/Users/Administrator/repos/XER/third_party/winsdk"
CRTVER = "14.44.17.14"
SDKV = "10.0.22621"
INC = ";".join([
    f"{WSDK}/VC/Tools/MSVC/{CRTVER}/include",
    f"{WSDK}/Windows Kits/10/Include/{SDKV}/ucrt",
    f"{WSDK}/Windows Kits/10/Include/{SDKV}/um",
    f"{WSDK}/Windows Kits/10/Include/{SDKV}/shared",
])

env = os.environ.copy()
env["INCLUDE"] = INC
env["MSYS2_ARG_CONV_EXCL"] = "*"

def compile_lib(name, subdir, extra_defs):
    objdir = os.path.join(OUT, name)
    os.makedirs(objdir, exist_ok=True)
    srcs = sorted(glob.glob(os.path.join(SRC, subdir, "*.cpp")))
    incs = [f"/I{SRC}/common", f"/I{SRC}/i18n", f"/I{SRC}"]
    defs = ["/DU_STATIC_IMPLEMENTATION", "/DU_COMMON_IMPLEMENTATION", "/DU_I18N_IMPLEMENTATION", "/DWIN32", "/D_CRT_SECURE_NO_WARNINGS"] + extra_defs
    failed = []
    def one(src):
        obj = os.path.join(objdir, os.path.basename(src)[:-4] + ".obj")
        if os.path.exists(obj):
            return None
        cmd = [CLANGCL, "/nologo", "/O2", "/MT", "/EHsc", "/std:c++17", "/c", src, f"/Fo{obj}"] + incs + defs
        r = subprocess.run(cmd, env=env, capture_output=True, text=True)
        if r.returncode != 0 or not os.path.exists(obj):
            return (os.path.basename(src), (r.stderr or r.stdout)[-300:])
        return None
    with ThreadPoolExecutor(max_workers=12) as ex:
        for res in ex.map(one, srcs):
            if res:
                failed.append(res)
    print(f"{name}: {len(srcs)} sources, {len(failed)} failed", flush=True)
    for f, e in failed[:3]:
        print(f"  FAIL {f}: {e[:200]}", flush=True)
    objs = glob.glob(os.path.join(objdir, "*.obj"))
    if objs and not failed:
        libpath = os.path.join(OUT, name + ".lib")
        # llvm-lib has command-line length limits — write a response file
        rsp = os.path.join(OUT, name + ".rsp")
        with open(rsp, "w") as f:
            f.write("/out:" + libpath.replace("\\", "/") + "\n")
            for o in objs:
                f.write(o.replace("\\", "/") + "\n")
        r = subprocess.run([LIB, "@" + rsp], env=env, capture_output=True, text=True)
        if os.path.exists(libpath):
            print(f"{name}.lib archived ({len(objs)} objects)", flush=True)
        else:
            print(f"{name} ARCHIVE_FAIL: {(r.stderr or r.stdout)[-200:]}", flush=True)
    return not failed

ok1 = compile_lib("icuuc", "common", [])
ok2 = compile_lib("icui18n", "i18n", [])
ok3 = compile_lib("icudata", "stubdata", [])
print("ICU_DONE", flush=True)
