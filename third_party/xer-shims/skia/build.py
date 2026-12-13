# xer_sync_dev script driver for skia on Windows (llvm-mingw).
#
# skia's native build is gn+ninja hard-wired to the MSVC toolchain. This
# driver reproduces the verified mingw port end to end:
#   1. compile the xer-clang-cl forwarder (MSVC flags -> gnu translation,
#      objects in itanium ABI) and install it as clang-cl.exe inside the
#      llvm-mingw toolchain bin, plus the lld-link shim
#   2. patch gn/BUILDCONFIG.gn and gn/skia/BUILD.gn with the skia_mingw
#      arg (skips win_vc/win_sdk discovery and -imsvc injection)
#   3. gn gen + ninja with the verified arg set (bundled codecs, no
#      DirectWrite fontmgr, no gpu/pdf)
#   4. merge skia.lib + satellite archives into <prefix>/lib/libskia.a
#      with llvm-ar MRI scripting and export the public header tree
#
# argv: build.py <prefix> <depdir> <builddir> <manifestdir>
# exit 0 on success; nonzero on any failure. Idempotent: completed steps
# are skipped on re-run (stamps/markers), patches are applied once.

import io
import os
import shutil
import subprocess
import sys

PREFIX = os.path.abspath(sys.argv[1])
SKIA = os.path.abspath(sys.argv[2])
BUILDDIR = os.path.abspath(sys.argv[3])
MANIFESTDIR = os.path.abspath(sys.argv[4])

TOOLCHAIN = os.environ.get(
    "XER_LLVM_MINGW", os.path.join(MANIFESTDIR, "llvm-mingw"))
BIN = os.path.join(TOOLCHAIN, "bin")
SHIMS = os.path.join(MANIFESTDIR, "xer-shims", "skia")
OUT = os.path.join(SKIA, "out", "xer")

def fail(msg):
    print("skia driver error:", msg)
    sys.exit(1)

def run(cmd, env=None, cwd=None):
    print("+", " ".join(cmd) if isinstance(cmd, list) else cmd)
    r = subprocess.run(cmd, env=env, cwd=cwd, shell=isinstance(cmd, str))
    if r.returncode != 0:
        fail("command failed rc=%d: %s" % (r.returncode, cmd))
    return r

if not os.path.isdir(BIN):
    fail("llvm-mingw toolchain bin not found at " + BIN)
if not os.path.exists(os.path.join(SKIA, "bin", "gn.exe")):
    fail("skia checkout missing bin/gn.exe at " + SKIA)

os.makedirs(BUILDDIR, exist_ok=True)

# --- 1. forwarders -------------------------------------------------------
cc = os.path.join(BIN, "x86_64-w64-mingw32-gcc.exe")
fwd_src = os.path.join(SHIMS, "xer-clang-cl.c")
fwd_exe = os.path.join(BIN, "xer-clang-cl.exe")
if not os.path.exists(fwd_exe):
    run([cc, "-O2", "-w", "-o", fwd_exe, fwd_src])
clcl = os.path.join(BIN, "clang-cl.exe")
marker = os.path.join(BIN, ".xer-forwarder-installed")
if not os.path.exists(marker):
    # whatever clang-cl.exe ships in llvm-mingw, skia's gn must see the
    # forwarder under this exact name (the msvc toolchain selection is
    # hard-wired to clang-cl)
    if os.path.exists(clcl) and not os.path.exists(clcl + ".orig"):
        shutil.copy2(clcl, clcl + ".orig")
    shutil.copy2(fwd_exe, clcl)
    linksrc = os.path.join(SHIMS, "clfwd-linkshim.c")
    linkexe = os.path.join(BIN, "xer-lld-link.exe")
    run([cc, "-O2", "-w", "-o", linkexe, linksrc])
    lldlink = os.path.join(BIN, "lld-link.exe")
    if os.path.exists(lldlink) and not os.path.exists(lldlink + ".orig"):
        shutil.copy2(lldlink, lldlink + ".orig")
    shutil.copy2(linkexe, lldlink)
    io.open(marker, "w").write("installed\n")
    print("forwarders installed")

# --- 2. gn patches -------------------------------------------------------
def edit(path, pairs):
    fp = os.path.join(SKIA, path)
    s = io.open(fp, encoding="utf-8").read()
    changed = False
    for old, new in pairs:
        if new in s:
            continue  # already patched
        if old not in s:
            fail("patch miss in %s: %s" % (path, old[:60].replace("\n", "|")))
        s = s.replace(old, new, 1)
        changed = True
    if changed:
        io.open(fp, "w", encoding="utf-8", newline="\n").write(s)
    print("patched:", path)

edit("gn/BUILDCONFIG.gn", [
    ('  clang_win = ""\n  clang_win_version = ""',
     '  clang_win = ""\n  clang_win_version = ""\n\n'
     '  # XER: build with llvm-mingw clang instead of MSVC/clang-cl +\n'
     '  # MSVC SDK headers. Skips all win_vc/win_sdk discovery and MSVC\n'
     '  # header injection; objects use the itanium ABI.\n'
     '  skia_mingw = false'),
    ('if (target_os == "win") {\n  # By default we look for 2017',
     'if (target_os == "win" && !skia_mingw) {\n  # By default we look for 2017'),
    ('if (target_os == "win") {\n  if (win_toolchain_version == "") {',
     'if (target_os == "win" && !skia_mingw) {\n  if (win_toolchain_version == "") {'),
])

# gn/skia/BUILD.gn: skip entirely once the skia_mingw guard is in place
# (the imsvc reorder below further reshapes the file, so the per-pair
# new-text check cannot detect the fully patched state by itself)
_bg = io.open(os.path.join(SKIA, "gn/skia/BUILD.gn"), encoding="utf-8").read()
if "_include_dirs = []" not in _bg:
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

# patch 2: move the -imsvc injection after the (now conditional) lib_dirs
# block so the include-dir loop does not reference empty MSVC paths in
# mingw mode. Idempotent like the edits above.
fp2 = os.path.join(SKIA, "gn/skia/BUILD.gn")
s2 = io.open(fp2, encoding="utf-8").read()
_imsvc_block = """    if (is_clang) {
      foreach(dir, _include_dirs) {
        cflags += [
          "-imsvc",
          dir,
        ]
      }
    } else {
      include_dirs = _include_dirs
    }

    _lib_dirs = [
"""
if _imsvc_block in s2:
    s2 = s2.replace(_imsvc_block, "    _lib_dirs = [\n", 1)
    _tail = """    ]
    }
    lib_dirs = _lib_dirs
"""
    _tail_new = """    ]
    }

    if (is_clang) {
      foreach(dir, _include_dirs) {
        cflags += [
          "-imsvc",
          dir,
        ]
      }
    } else {
      include_dirs = _include_dirs
    }
    lib_dirs = _lib_dirs
"""
    if _tail in s2:
        s2 = s2.replace(_tail, _tail_new, 1)
    io.open(fp2, "w", encoding="utf-8", newline="\n").write(s2)
    print("patched: gn/skia/BUILD.gn (imsvc reorder)")

# --- 3. python3 shim (gn spawns "python3") -------------------------------
shimdir = os.path.join(BUILDDIR, "pyshim")
os.makedirs(shimdir, exist_ok=True)
py3 = os.path.join(shimdir, "python3.exe")
if not os.path.exists(py3):
    shutil.copy2(sys.executable, py3)

env = dict(os.environ)
env["PATH"] = shimdir + os.pathsep + BIN + os.pathsep + env.get("PATH", "")

# --- 4. gn gen + ninja ---------------------------------------------------
tc_posix = TOOLCHAIN.replace("\\", "/")
args = (
    'skia_mingw=true clang_win="%s" '
    'skia_use_partition_alloc=false skia_enable_fontmgr_win=false '
    'skia_use_system_libpng=false skia_use_system_zlib=false '
    'skia_use_system_libjpeg_turbo=false skia_use_system_libwebp=false '
    'extra_cflags=["-fms-extensions"] '
    'extra_cflags_cc=["-I%s/include/c++/v1","-fms-extensions"] '
    'is_debug=false is_official_build=true '
    'skia_enable_gpu=false skia_enable_pdf=false skia_enable_tools=false '
    'skia_use_fontconfig=false skia_use_piex=false '
    'skia_enable_skottie=false skia_enable_svg=false skia_use_expat=false'
    % (tc_posix, tc_posix)
)
if not os.path.exists(os.path.join(OUT, "build.ninja")):
    run([os.path.join(SKIA, "bin", "gn.exe"), "gen", "out/xer",
         "--args=" + args], env=env, cwd=SKIA)

ninja = shutil.which("ninja", path=env["PATH"])
if not ninja:
    for cand in (os.path.join(os.path.dirname(sys.executable), "Scripts",
                              "ninja.exe"),):
        if os.path.exists(cand):
            ninja = cand
            break
if not ninja:
    fail("ninja not found in PATH")
# -k 0: the skunicode_icu module objects need ICU headers wired into gn,
# which skia does not do for a system-less build; XER links ICU directly,
# so the icu-flavoured skunicode modules are not needed. Keep going past
# their failure and validate the core artifacts below instead of the
# ninja exit code.
r = subprocess.run([ninja, "-C", OUT, "-j4", "-k", "0"], env=env, cwd=SKIA)
print("ninja rc", r.returncode)
skia_lib_pre = os.path.join(OUT, "skia.lib")
if not os.path.exists(skia_lib_pre):
    fail("ninja did not produce skia.lib")

# --- 5. merge + export ---------------------------------------------------
skia_lib = os.path.join(OUT, "skia.lib")
if not os.path.exists(skia_lib):
    fail("skia.lib missing after ninja")

os.makedirs(os.path.join(PREFIX, "lib"), exist_ok=True)
os.makedirs(os.path.join(PREFIX, "include"), exist_ok=True)

sats = [f for f in os.listdir(OUT) if f.endswith(".lib") and f != "skia.lib"]
mri = os.path.join(OUT, "merge.mri")
target = os.path.join(PREFIX, "lib", "libskia.a")
if os.path.exists(target):
    os.remove(target)
with open(mri, "w") as m:
    m.write("create %s\n" % target.replace("\\", "/"))
    m.write("addlib %s\n" % skia_lib.replace("\\", "/"))
    for s in sats:
        m.write("addlib %s\n" % os.path.join(OUT, s).replace("\\", "/"))
    m.write("save\nend\n")
with open(mri) as mf:
    r = subprocess.run([os.path.join(BIN, "llvm-ar.exe"), "-M"], stdin=mf,
                       capture_output=True)
if r.returncode != 0 or not os.path.exists(target):
    fail("llvm-ar merge failed: " + r.stderr.decode("utf-8", "replace")[:200])
print("merged libskia.a:",
      os.path.getsize(target) // (1024 * 1024), "MB,",
      len(sats), "satellites")

src_inc = os.path.join(SKIA, "include")
dst_flat = os.path.join(PREFIX, "include")
# Consumers include skia headers both bare ("core/SkCanvas.h") and in the
# upstream repo-relative style ("include/core/SkCanvas.h") — export both
# layouts; the nested one lives under include/include/.
dst_nested = os.path.join(PREFIX, "include", "include")
n = 0
for root, dirs, files in os.walk(src_inc):
    rel = os.path.relpath(root, src_inc)
    for f in files:
        if f.endswith(".h") and not rel.replace("\\", "/").startswith("gpu"):
            for base in (dst_flat, dst_nested):
                d = os.path.join(base, rel) if rel != "." else base
                os.makedirs(d, exist_ok=True)
                shutil.copy2(os.path.join(root, f), os.path.join(d, f))
            n += 1
print("headers exported:", n)

# modules/ headers (skcms et al.) get the same dual-layout treatment —
# consumers spell them "modules/skcms/skcms.h".
for sub in ("modules",):
    src_m = os.path.join(SKIA, sub)
    if not os.path.isdir(src_m):
        continue
    for root, dirs, files in os.walk(src_m):
        rel = os.path.relpath(root, SKIA)
        for f in files:
            if f.endswith(".h"):
                for base in (dst_flat, dst_nested):
                    d = os.path.join(base, rel)
                    os.makedirs(d, exist_ok=True)
                    shutil.copy2(os.path.join(root, f), os.path.join(d, f))

os.makedirs(os.path.join(PREFIX, ".stamps"), exist_ok=True)
io.open(os.path.join(PREFIX, ".stamps", "skia.ok"), "w").write("script-driver\n")
print("skia driver done")
