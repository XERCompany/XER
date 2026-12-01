#!/usr/bin/env bash
# BootstrapXERSyncDev.sh — build the xer_sync_dev tool from this repository.
#
# 1. installs toolchain packages (apt: g++, jsoncpp, curl, libarchive, libclang)
# 2. compiles tools/xer_sync_dev (+ archive manager) into ./xer_sync_dev
# 3. runs selftest
#
# Library configuration is NOT in the tool — it is read at runtime from
# XERCompany/XERSyncDevRaw (libraries/<name>/XERRaw.txt, deps-config.json).
#
# Usage:  ./BootstrapXERSyncDev.sh
set -euo pipefail
cd "$(dirname "$0")"

echo "[Bootstrap]: xer_sync_dev toolchain"

if ! command -v g++ >/dev/null 2>&1 || [ ! -e /usr/include/jsoncpp/json/json.h ]; then
    echo "[Toolchain]: apt install build deps"
    sudo apt-get update -qq
    sudo apt-get install -y -qq g++ git curl libjsoncpp-dev libcurl4-openssl-dev \
        libarchive-dev libclang-dev llvm-dev cmake ninja-build >/dev/null
fi

echo "[Build]: compiling xer_sync_dev"
INC="-Itools/xer_sync_dev -Isrc -Isrc/content/archive"
LIBS="-ljsoncpp -lcurl -larchive"
for d in /usr/include/jsoncpp /usr/local/include/jsoncpp; do [ -d "$d" ] && INC="$INC -I$d" && break; done
for d in /usr/lib/llvm-*/include; do [ -d "$d" ] && INC="$INC -I$d" && break; done
CLANG_LIB=""
for l in clang-14 clang-15 clang-16 clang-17 clang-18 clang; do
    if ldconfig -p 2>/dev/null | grep -q "libclang" || ls /usr/lib/llvm-*/lib/libclang* >/dev/null 2>&1; then
        CLANG_LIB="-l${l}"; break
    fi
done
[ -n "$CLANG_LIB" ] && LIBS="$LIBS $CLANG_LIB" && INC="$INC -DXER_SYNC_DEV_HAVE_LIBCLANG=1" \
    && echo "[Clang Index]: libclang enabled"

g++ -std=c++2b -O1 -o xer_sync_dev \
    tools/xer_sync_dev/*.cc src/content/archive/archive_manager.cc \
    $INC $LIBS

echo "[Verify]: selftest"
if ./xer_sync_dev --selftest; then
    echo "[Installer]: done -> $(pwd)/xer_sync_dev"
    cat <<EOF2

Ready. Examples:
  ./xer_sync_dev --search ffmpeg
  ./xer_sync_dev --install "ffmpeg;v8" --manifest third_party/3RD.xersyunc
  ./xer_sync_dev --cmake-build-all third_party/3RD.xersyunc
EOF2
else
    echo "[Error]: selftest failed" >&2
    exit 1
fi
