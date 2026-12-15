#!/usr/bin/env bash
# Install.sh — provision the XER build toolchain from scratch (Linux/macOS).
#
# Everything lands in <repo>/third_party/toolchains/:
#   llvm-project/   clang + lld (official LLVM release archive)
#   ninja/          ninja binary
#   gn/             gn binary (Chromium CIPD)
#
# xwin is Windows-only and intentionally absent here — native builds use the
# host sysroot. Idempotent: existing tools are skipped.
#
# Usage:  bash Install.sh  [toolchain-root]

set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="${1:-$REPO/third_party/toolchains}"
DL="$ROOT/.downloads"
mkdir -p "$DL"

LLVM_VERSION=21.1.0
NINJA_VERSION=1.13.2

uname_s="$(uname -s)"
uname_m="$(uname -m)"
case "$uname_s" in
    Linux)  os=linux ;;
    Darwin) os=darwin ;;
    *) echo "unsupported host: $uname_s" >&2; exit 1 ;;
esac
case "$uname_m" in
    x86_64|amd64)  arch=x86_64 ;;
    arm64|aarch64) arch=aarch64 ;;
    *) echo "unsupported arch: $uname_m" >&2; exit 1 ;;
esac

get() { # url dest
    if [ -f "$2" ]; then return; fi
    echo "download  $1"
    curl -fL --retry 3 -o "$2.partial" "$1"
    mv "$2.partial" "$2"
}

# ------------------------------------------------------------------ llvm ---
LLVM_DIR="$ROOT/llvm-project"
if [ ! -x "$LLVM_DIR/bin/clang" ]; then
    echo '=== llvm-project ==='
    if [ "$os" = linux ]; then
        case "$arch" in
            x86_64)  asset="clang+llvm-$LLVM_VERSION-x86_64-linux-gnu-ubuntu-22.04.tar.xz" ;;
            aarch64) asset="clang+llvm-$LLVM_VERSION-aarch64-linux-gnu.tar.xz" ;;
        esac
    else
        asset="clang+llvm-$LLVM_VERSION-$arch-apple-darwin.tar.xz"
    fi
    tgz="$DL/$asset"
    get "https://github.com/llvm/llvm-project/releases/download/llvmorg-$LLVM_VERSION/$asset" "$tgz"
    stage="$DL/llvm-stage"
    rm -rf "$stage"; mkdir -p "$stage"
    tar -xf "$tgz" -C "$stage"
    inner="$(find "$stage" -mindepth 1 -maxdepth 1 -type d | head -1)"
    mv "$inner" "$LLVM_DIR"
    rm -rf "$stage"
fi
echo "ok        llvm-project  $LLVM_DIR"

# ----------------------------------------------------------------- ninja ---
NINJA_DIR="$ROOT/ninja"
if [ ! -x "$NINJA_DIR/ninja" ]; then
    echo '=== ninja ==='
    case "$os-$arch" in
        linux-x86_64)   asset=ninja-linux.zip ;;
        linux-aarch64)  asset=ninja-linux-aarch64.zip ;;
        darwin-x86_64)  asset=ninja-mac.zip ;;
        darwin-aarch64) asset=ninja-mac.zip ;;
    esac
    zip="$DL/ninja.zip"
    get "https://github.com/ninja-build/ninja/releases/download/v$NINJA_VERSION/$asset" "$zip"
    mkdir -p "$NINJA_DIR"
    tar -xf "$zip" -C "$NINJA_DIR" 2>/dev/null || unzip -o "$zip" -d "$NINJA_DIR"
    chmod +x "$NINJA_DIR/ninja" || true
fi
echo "ok        ninja         $NINJA_DIR"

# -------------------------------------------------------------------- gn ---
GN_DIR="$ROOT/gn"
if [ ! -x "$GN_DIR/gn" ]; then
    echo '=== gn ==='
    zip="$DL/gn.zip"
    get "https://chrome-infra-packages.appspot.com/dl/gn/gn/$os-amd64/+/latest" "$zip"
    mkdir -p "$GN_DIR"
    unzip -o "$zip" -d "$GN_DIR" 2>/dev/null || python3 -c "
import zipfile, sys
zipfile.ZipFile(sys.argv[1]).extractall(sys.argv[2])" "$zip" "$GN_DIR"
    chmod +x "$GN_DIR/gn" || true
fi
echo "ok        gn            $GN_DIR"

# posix shell+make are part of every unix host — nothing to provision.

echo
echo 'Toolchain ready. Configure deps superbuild with:'
echo '  cmake -S tools/build-deps -B third_party/.build-deps -G Ninja'
