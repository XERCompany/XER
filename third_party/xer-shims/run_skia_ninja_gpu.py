import os, subprocess, sys
REPO = r"C:\Users\Administrator\repos\XER"
SKIA = os.path.join(REPO, "third_party", "skia")
OUT = os.path.join(SKIA, "out", "msvc-gpu")
env = os.environ.copy()
env["PATH"] = r"C:\Program Files\Python313\Scripts;" + os.environ.get("PATH", "")
env["MSYS2_ARG_CONV_EXCL"] = "*"
ninja = r"C:\Program Files\Python313\Scripts\ninja.exe"
if not os.path.exists(ninja):
    import shutil
    ninja = shutil.which("ninja", path=env["PATH"])
r = subprocess.run([ninja, "-C", OUT, "-j8", "-k", "0"], env=env, cwd=SKIA,
                   capture_output=True, text=True)
lines = (r.stdout + r.stderr).splitlines()
errs = [l for l in lines if "error" in l.lower()]
print("ninja rc", r.returncode, "error-lines", len(errs), flush=True)
for e in errs[:6]:
    print(e[:220], flush=True)
print("skia.lib:", os.path.exists(os.path.join(OUT, "skia.lib")), flush=True)
print("SKIA_NINJA_DONE", flush=True)
