#!/usr/bin/env bash
# bootstrap_windows.sh — build xer_sync_dev bootstrap libs natively on
# Windows with LLVM clang-cl (no MSYS2/vcpkg). Writes per-lib .bat files
# to avoid nested cmd quoting hell.

set -uo pipefail
cd "$(dirname "$0")"
BOOT="$(pwd)"
mkdir -p "$BOOT/out"

VCVARS='C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat'
CMAKE='C:\Program Files\CMake\bin\cmake.exe'

# build_lib <name> [extra cmake args...]
build_lib() {
    local name="$1"; shift
    local src="$BOOT/$name"
    local bld="$BOOT/b-$name"
    mkdir -p "$bld"
    local args=""
    for a in "$@"; do args="$args $a"; done
    cat > "$bld/do.bat" <<EOF
@echo off
call "$VCVARS" >nul 2>&1
cd /d "$(cygpath -w "$bld")"
"$CMAKE" -G Ninja "$(cygpath -w "$src")" -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER="C:/Program Files/LLVM/bin/clang-cl.exe" -DCMAKE_CXX_COMPILER="C:/Program Files/LLVM/bin/clang-cl.exe" -DBUILD_SHARED_LIBS=OFF$args > cmake-out.log 2>&1
if errorlevel 1 (echo CMAKE-CONFIGURE-FAILED & exit /b 1)
ninja > ninja-out.log 2>&1
if errorlevel 1 (echo NINJA-FAILED & exit /b 1)
echo BUILD-OK
EOF
    echo "=== $name ==="
    ( cd "$bld" && cmd //c do.bat )
    local rc=$?
    if [ $rc -ne 0 ]; then
        echo "$name FAILED — tail of logs:"
        tail -5 "$bld/cmake-out.log" 2>/dev/null
        tail -5 "$bld/ninja-out.log" 2>/dev/null
    fi
    return $rc
}

ZW="$(cygpath -m "$BOOT/zlib")"
ZB="$(cygpath -m "$BOOT/b-zlib")"

build_lib zlib -DZLIB_BUILD_EXAMPLES=OFF
build_lib jsoncpp -DJSONCPP_WITH_TESTS=OFF -DJSONCPP_WITH_POST_BUILD_UNITTEST=OFF -DJSONCPP_WITH_EXAMPLE=OFF -DBUILD_OBJECT_LIBS=OFF -DBUILD_STATIC_LIBS=ON
build_lib libarchive -DENABLE_TEST=OFF -DENABLE_OPENSSL=OFF -DENABLE_LIBB2=OFF -DENABLE_LZ4=OFF -DENABLE_LZO=OFF -DENABLE_ZSTD=OFF -DENABLE_NETTLE=OFF -DENABLE_XML=OFF -DENABLE_EXPAT=OFF -DENABLE_PCREPOSIX=OFF -DENABLE_CNG=OFF -DENABLE_TAR=OFF -DENABLE_CPIO=OFF -DENABLE_CAT=OFF -DENABLE_ACL=OFF -DENABLE_XATTR=OFF -DENABLE_ICONV=OFF -DENABLE_WERROR=OFF -DENABLE_UNZIP=OFF -DENABLE_ZLIB=ON "-DZLIB_INCLUDE_DIR=$ZW" "-DZLIB_LIBRARY=$ZB/libzs.lib"
build_lib curl -DBUILD_CURL_EXE=OFF -DBUILD_TESTING=OFF -DCURL_USE_SCHANNEL=ON -DCURL_USE_LIBPSL=OFF -DCURL_USE_LIBSSH2=OFF -DUSE_NGHTTP2=OFF -DCURL_ZSTD=OFF -DCURL_BROTLI=OFF -DCURL_USE_LIBUV=OFF "-DZLIB_INCLUDE_DIR=$ZW" "-DZLIB_LIBRARY=$ZB\\zlibstatic.lib" -DCURL_DISABLE_LDAP=ON -DCURL_DISABLE_LDAPS=ON

echo "=== summary ==="
for l in zlib jsoncpp libarchive curl; do
    if ls "$BOOT/b-$l"/*.lib >/dev/null 2>&1; then echo "$l: OK ($(ls "$BOOT/b-$l"/*.lib 2>/dev/null | head -1 | xargs basename 2>/dev/null))"; else echo "$l: MISSING"; fi
done
