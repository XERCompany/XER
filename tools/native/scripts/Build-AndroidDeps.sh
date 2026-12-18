#!/usr/bin/env bash
# Build the XER Android native dependency prefixes used by JNI/APK builds.
# Usage:
#   tools/native/scripts/Build-AndroidDeps.sh [abi ...]
# Default ABIs match the Gradle APKs: arm64-v8a armeabi-v7a x86_64.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
if [ "$#" -gt 0 ]; then
    ABIS=("$@")
else
    ABIS=(arm64-v8a armeabi-v7a x86_64)
fi

if ! command -v cmake >/dev/null 2>&1; then
    echo "cmake is required" >&2
    exit 1
fi
if ! command -v ninja >/dev/null 2>&1; then
    echo "ninja is required" >&2
    exit 1
fi

for abi in "${ABIS[@]}"; do
    case "$abi" in
        arm64-v8a|armeabi-v7a|x86|x86_64) ;;
        *) echo "unsupported Android ABI: $abi" >&2; exit 2 ;;
    esac

    build_dir="$ROOT/third_party/.build-native-$abi"
    echo "==> XER Android native deps: $abi"
    cmake_args=(-DXER_ANDROID_ABI="$abi")
    if [ -n "${XER_ANDROID_API:-}" ]; then
        cmake_args+=(-DXER_ANDROID_API="$XER_ANDROID_API")
    fi
    if [ -n "${XER_ANDROID_NDK:-}" ]; then
        cmake_args+=(-DXER_ANDROID_NDK="$XER_ANDROID_NDK")
    fi
    cmake -S "$ROOT/tools/build-deps/native" -B "$build_dir" -G Ninja "${cmake_args[@]}"
    cmake --build "$build_dir" --target prefix-native --parallel "${XER_NATIVE_JOBS:-$(nproc 2>/dev/null || echo 2)}"
done

echo "Android native prefixes are ready under $ROOT/third_party/prefix-native"
