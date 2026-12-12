#!/usr/bin/env bash
# bootstrap_linux.sh — build xer_sync_dev standalone on Linux, without a
# full XER CMake configure.
#
# Why this exists: the in-tree CMake target links XER_Archive/jsoncpp/
# libcurl through the root CMakeLists, whose ~80 find_package() calls
# only pass once dependencies are present — but fetching those
# dependencies is xer_sync_dev's own job (chicken-and-egg). On Windows
# the MSYS2 clang64 packages break the cycle; on Linux the bootstrap
# links the three small system libs the tool needs (jsoncpp, libcurl,
# libarchive) and nothing else. Every *project* dependency still comes
# from `xer_sync_dev sync` — this script never installs project libs.
#
# Prerequisites (apt, toolchain-only + the three bootstrap libs):
#   sudo apt-get install -y g++ libjsoncpp-dev libcurl4-openssl-dev libarchive-dev
#
# Usage:
#   tools/xer_sync_dev/bootstrap_linux.sh [output-path]
#   # default output: /tmp/xer_sync_dev
#
# Then:
#   /tmp/xer_sync_dev sync third_party/3RD.xersyunc
#   /tmp/xer_sync_dev cmake-gen third_party/3RD.xersyunc   # host platform = linux

set -euo pipefail

cd "$(dirname "$0")/../.."   # repo root

out="${1:-/tmp/xer_sync_dev}"

inc=()
for d in /usr/include/jsoncpp /usr/local/include/jsoncpp; do
    [ -d "$d" ] && inc+=("-I$d")
done

# libclang (clang index) powers the include-graph analysis used for
# cmake-build-all ordering and cmake-gen edge detection. Optional —
# without it the tool falls back to the textual #include scan.
clang_flags=()
clang_libs=()
for prefix in /usr/lib/llvm-20 /usr/lib/llvm-19 /usr/lib/llvm-18 \
              /usr/lib/llvm-17 /usr/lib/llvm-16 /usr/lib/llvm-15 \
              /usr/lib/llvm-14; do
    if [ -f "$prefix/include/clang-c/Index.h" ]; then
        ver="${prefix##*llvm-}"
        clang_flags+=("-I$prefix/include"
            "-DXER_SYNC_DEV_HAVE_LIBCLANG=1"
            "-DXER_SYNC_DEV_SYSROOT_INCLUDE=\"$prefix/include\"")
        clang_libs+=("-lclang-$ver")
        echo "libclang: $prefix"
        break
    fi
done

g++ -std=c++2b -O1 -o "$out" \
    tools/xer_sync_dev/main.cc \
    tools/xer_sync_dev/commands.cc \
    tools/xer_sync_dev/builder.cc \
    tools/xer_sync_dev/deps_config.cc \
    tools/xer_sync_dev/deps_scan.cc \
    tools/xer_sync_dev/xer_raw_registry.cc \
    tools/xer_sync_dev/selftest.cc \
    tools/xer_sync_dev/manifest.cc \
    tools/xer_sync_dev/state.cc \
    tools/xer_sync_dev/process_util.cc \
    tools/xer_sync_dev/git_ops.cc \
    tools/xer_sync_dev/analyzer.cc \
    tools/xer_sync_dev/cmake_gen.cc \
    src/content/archive/archive_manager.cc \
    -Itools/xer_sync_dev -Isrc -Isrc/content/archive \
    "${inc[@]}" \
    "${clang_flags[@]}" \
    -ljsoncpp -lcurl -larchive "${clang_libs[@]}"

echo "built: $out"
echo "sanity: $("$out" selftest 2>/dev/null | tail -1 || echo 'selftest failed to run')"
