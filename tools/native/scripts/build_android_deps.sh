#!/usr/bin/env bash
# Build the Android-facing project dependencies with xer_sync_dev only.
# The xer_sync_dev binary path may be passed as $1; the default matches CI.
set -euo pipefail

repo_root="$(cd "$(dirname "$0")/../../.." && pwd)"
cd "$repo_root"

xer_sync_dev_bin="${1:-/tmp/xer_sync_dev}"
manifest="third_party/3RD.xersyunc"
android_prefix="$repo_root/third_party/.xersync-android/prefix"

if [[ ! -x "$xer_sync_dev_bin" ]]; then
    echo "xer_sync_dev not found at $xer_sync_dev_bin" >&2
    exit 1
fi
if [[ -z "${ANDROID_HOME:-}" ]]; then
    echo "ANDROID_HOME is not set" >&2
    exit 1
fi

ndk_root="${ANDROID_NDK_HOME:-${ANDROID_NDK_ROOT:-}}"
if [[ -z "$ndk_root" ]]; then
    ndk_root="$(find "$ANDROID_HOME/ndk" -mindepth 1 -maxdepth 1 -type d 2>/dev/null | sort -V | tail -1 || true)"
fi
if [[ -z "$ndk_root" || ! -f "$ndk_root/build/cmake/android.toolchain.cmake" ]]; then
    echo "Android NDK not found under ANDROID_HOME/ANDROID_NDK_HOME" >&2
    exit 1
fi

# Keep the xer_sync_dev command sequence explicit and visible: dependency
# acquisition, manifest registration, cmake patch generation, then build.
"$xer_sync_dev_bin" sync "$manifest" --dep abseil-cpp
"$xer_sync_dev_bin" --install "abseil-cpp" --manifest "$manifest"
"$xer_sync_dev_bin" cmake-gen "$manifest" --dep abseil-cpp --platform linux --force

for abi in arm64-v8a armeabi-v7a x86_64; do
    # xer_sync_dev currently reuses one umbrella build directory per dep. The
    # ABI matrix therefore starts each cross-configure from a clean wrapper;
    # source checkouts in third_party stay shared.
    rm -rf "$repo_root/third_party/.xersync-build/abseil-cpp"
    export XER_SYNC_DEV_CMAKE_ARGS="-DCMAKE_TOOLCHAIN_FILE=$ndk_root/build/cmake/android.toolchain.cmake -DANDROID_ABI=$abi -DANDROID_PLATFORM=android-26 -DCMAKE_SYSTEM_NAME=Android"
    "$xer_sync_dev_bin" --cmake-build-all "$manifest" \
        --dep abseil-cpp \
        --install_dir_deps "$android_prefix/$abi" \
        --force
done
unset XER_SYNC_DEV_CMAKE_ARGS

printf 'xer_sync_dev Android dependency prefix: %s\n' "$android_prefix"
