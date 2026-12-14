#!/usr/bin/env python3
"""Batch MSVC-side dependency rebuild driver for the pure llvm-project
toolchain (clang-cl + lld-link + xwin sysroot).

Usage: python tools/build-msvc-deps.py [dep ...]
No args builds the full quick-cmake batch. Per-dep build trees live in
$MSVC_BUILD_ROOT (default third_party/.xersync-build/build-msvc) and
artifacts install into $MSVC_PREFIX (default third_party/.xersync-build/prefix-msvc).

Environment notes (hard-won on the build box):
- cmake must be an explicit path; pip-shim cmake works.
- ffmpeg needs NO rebuild: the prebuilt C-ABI DLLs + shipped .lib import
  libs link and run fine under clang-cl/lld-link (verified avformat_version
  at runtime). Copy them from third_party/ffmpeg-builds.
- header-only deps (eigen3, range-v3, cereal, fast_float) need no build:
  copy include trees into the prefix.
"""
import subprocess, os, shutil, sys

CMAKE = os.environ.get("CMAKE", r"C:\Program Files\Python313\Scripts\cmake.exe")
NINJA_DIR = None  # ninja from cmake pip package
REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TC = os.path.join(REPO, "cmake", "platforms", "windows-clangcl-x64.cmake")
PFX = os.environ.get("MSVC_PREFIX", os.path.join(REPO, "third_party", ".xersync-build", "prefix-msvc"))
TP = os.path.join(REPO, "third_party")
BUILD = os.environ.get("MSVC_BUILD_ROOT", os.path.join(REPO, "third_party", ".xersync-build", "build-msvc"))

env = os.environ.copy()
llvm_bin = os.path.join(REPO, "third_party", "llvm-project", "bin")
env["PATH"] = os.path.dirname(CMAKE) + ";" + llvm_bin + ";" + env.get("PATH", "")

DEPS = [
    ("jsoncpp", "jsoncpp", ["-DBUILD_SHARED_LIBS=OFF","-DJSONCPP_WITH_TESTS=OFF","-DJSONCPP_WITH_POST_BUILD_UNITTEST=OFF"]),
    ("yaml-cpp", "yaml-cpp", ["-DBUILD_SHARED_LIBS=OFF","-DYAML_CPP_BUILD_TESTS=OFF","-DYAML_CPP_BUILD_TOOLS=OFF"]),
    ("pugixml", "pugixml", ["-DBUILD_SHARED_LIBS=OFF","-DBUILD_TESTS=OFF"]),
    ("zstd", os.path.join("zstd","build","cmake"), ["-DBUILD_SHARED_LIBS=OFF","-DZSTD_BUILD_PROGRAMS=OFF","-DZSTD_BUILD_TESTS=OFF"]),
    ("lz4", os.path.join("lz4","build","cmake"), ["-DBUILD_SHARED_LIBS=OFF","-DLZ4_BUILD_CLI=OFF"]),
    ("snappy", "snappy", ["-DBUILD_SHARED_LIBS=OFF","-DSNAPPY_BUILD_TESTS=OFF","-DSNAPPY_BUILD_BENCHMARKS=OFF"]),
    ("fftw3", "fftw3", ["-DBUILD_SHARED_LIBS=OFF","-DBUILD_TESTS=OFF","-DCMAKE_POLICY_VERSION_MINIMUM=3.5"]),
    ("libuv", "libuv", ["-DBUILD_SHARED_LIBS=OFF","-DLIBUV_BUILD_TESTS=OFF","-DLIBUV_BUILD_BENCH=OFF"]),
    ("libjpeg-turbo", "libjpeg-turbo", ["-DENABLE_SHARED=OFF","-DWITH_SIMD=OFF","-DCMAKE_POLICY_VERSION_MINIMUM=3.5"]),
    ("curl", "curl", ["-DBUILD_SHARED_LIBS=OFF","-DCURL_USE_OPENSSL=ON","-DCURL_USE_LIBPSL=OFF","-DBUILD_CURL_EXE=OFF","-DBUILD_TESTING=OFF","-DUSE_NGHTTP2=OFF","-DCURL_BROTLI=OFF","-DCURL_ZSTD=OFF","-DUSE_LIBIDN2=OFF","-DCURL_USE_LIBSSH2=OFF","-DCURL_DISABLE_LDAP=ON"]),
    ("libarchive", "libarchive", ["-DBUILD_SHARED_LIBS=OFF","-DENABLE_TEST=OFF","-DENABLE_WERROR=OFF"]),
    ("assimp", "assimp", ["-DBUILD_SHARED_LIBS=OFF","-DASSIMP_BUILD_TESTS=OFF","-DASSIMP_BUILD_ASSIMP_TOOLS=OFF","-DASSIMP_BUILD_SAMPLES=OFF","-DASSIMP_BUILD_ZLIB=ON"]),
]

only = sys.argv[1:] if len(sys.argv) > 1 else None
for name, srcsub, extra in DEPS:
    if only and name not in only:
        continue
    print(f"== {name} ==", flush=True)
    bdir = os.path.join(BUILD, name)
    shutil.rmtree(bdir, ignore_errors=True)
    os.makedirs(bdir, exist_ok=True)
    src = os.path.join(TP, srcsub.replace("/", os.sep))
    cmd = [CMAKE, "-G", "Ninja", src, f"-DCMAKE_TOOLCHAIN_FILE={TC}",
           "-DCMAKE_BUILD_TYPE=Release", f"-DCMAKE_INSTALL_PREFIX={PFX}"] + extra
    r = subprocess.run(cmd, cwd=bdir, env=env, capture_output=True, text=True)
    if r.returncode != 0:
        print(f"CFG_FAIL {name}", flush=True)
        print((r.stderr or r.stdout)[-400:], flush=True)
        continue
    r = subprocess.run([CMAKE, "--build", ".", "--parallel"], cwd=bdir, env=env, capture_output=True, text=True)
    errs = [l for l in (r.stdout + r.stderr).splitlines() if "error:" in l.lower()][:2]
    for e in errs: print(e, flush=True)
    r2 = subprocess.run([CMAKE, "--install", "."], cwd=bdir, env=env, capture_output=True, text=True)
    print(("OK " if r2.returncode == 0 else "INSTALL_FAIL ") + name, flush=True)
print("BATCH_DONE", flush=True)
