# XerClangAndroid.cmake — Android Clang toolchain for XER native dependencies.
#
# Thin project-owned wrapper around the Android NDK toolchain. It exists so
# every Android dependency configure receives the same ABI/API/STL policy and
# so dependency code never discovers toolchain pieces accidentally.
#
# Required cache variables:
#   XER_ANDROID_ABI      arm64-v8a | armeabi-v7a | x86 | x86_64
# Optional cache variables:
#   XER_ANDROID_API      default 26
#   XER_ANDROID_NDK      NDK root; otherwise ANDROID_NDK_HOME/ANDROID_NDK_ROOT
#                        or the newest NDK under ANDROID_HOME/SDK_ROOT

cmake_minimum_required(VERSION 3.22.1)

# CMake try-compile projects re-include this file but forward only standard
# CMAKE_/ANDROID_ cache entries, not project-spelled XER_ANDROID_* variables.
# Accept the standard spelling as a fallback so compiler detection re-enters
# the same configuration instead of failing spuriously.
if(NOT XER_ANDROID_ABI)
    if(DEFINED ENV{XER_ANDROID_ABI})
        set(XER_ANDROID_ABI "$ENV{XER_ANDROID_ABI}")
    elseif(CMAKE_ANDROID_ARCH_ABI)
        set(XER_ANDROID_ABI "${CMAKE_ANDROID_ARCH_ABI}")
    elseif(ANDROID_ABI)
        set(XER_ANDROID_ABI "${ANDROID_ABI}")
    endif()
endif()
if(NOT XER_ANDROID_API)
    if(DEFINED ENV{XER_ANDROID_API})
        set(XER_ANDROID_API "$ENV{XER_ANDROID_API}")
    elseif(ANDROID_PLATFORM MATCHES "^android-([0-9]+)$")
        set(XER_ANDROID_API "${CMAKE_MATCH_1}")
    elseif(ANDROID_NATIVE_API_LEVEL)
        set(XER_ANDROID_API "${ANDROID_NATIVE_API_LEVEL}")
    elseif(CMAKE_SYSTEM_VERSION MATCHES "^[0-9]+$" AND CMAKE_SYSTEM_NAME STREQUAL "Android")
        set(XER_ANDROID_API "${CMAKE_SYSTEM_VERSION}")
    else()
        set(XER_ANDROID_API 26)
    endif()
endif()
if(NOT XER_ANDROID_NDK)
    if(DEFINED ENV{XER_ANDROID_NDK})
        set(XER_ANDROID_NDK "$ENV{XER_ANDROID_NDK}")
    elseif(CMAKE_ANDROID_NDK)
        set(XER_ANDROID_NDK "${CMAKE_ANDROID_NDK}")
    elseif(ANDROID_NDK)
        set(XER_ANDROID_NDK "${ANDROID_NDK}")
    endif()
endif()

if(XER_ANDROID_ABI)
    set(ENV{XER_ANDROID_ABI} "${XER_ANDROID_ABI}")
endif()
if(XER_ANDROID_API)
    set(ENV{XER_ANDROID_API} "${XER_ANDROID_API}")
endif()
if(XER_ANDROID_NDK)
    set(ENV{XER_ANDROID_NDK} "${XER_ANDROID_NDK}")
endif()

if(NOT XER_ANDROID_ABI)
    message(FATAL_ERROR "XerClangAndroid: pass -DXER_ANDROID_ABI=<arm64-v8a|armeabi-v7a|x86|x86_64>")
endif()
if(NOT XER_ANDROID_ABI MATCHES "^(arm64-v8a|armeabi-v7a|x86|x86_64)$")
    message(FATAL_ERROR "XerClangAndroid: unsupported XER_ANDROID_ABI='${XER_ANDROID_ABI}'")
endif()

if(NOT XER_ANDROID_NDK)
    foreach(_candidate IN ITEMS
            "$ENV{ANDROID_NDK_HOME}"
            "$ENV{ANDROID_NDK_ROOT}"
            "$ENV{ANDROID_NDK}")
        if(_candidate AND EXISTS "${_candidate}/build/cmake/android.toolchain.cmake")
            set(XER_ANDROID_NDK "${_candidate}")
            break()
        endif()
    endforeach()
endif()

if(NOT XER_ANDROID_NDK)
    foreach(_sdk IN ITEMS "$ENV{ANDROID_HOME}" "$ENV{ANDROID_SDK_ROOT}")
        if(_sdk AND EXISTS "${_sdk}/ndk")
            file(GLOB _xer_ndk_versions LIST_DIRECTORIES true "${_sdk}/ndk/*")
            if(_xer_ndk_versions)
                list(SORT _xer_ndk_versions COMPARE NATURAL ORDER DESCENDING)
                list(GET _xer_ndk_versions 0 _xer_ndk_latest)
                if(EXISTS "${_xer_ndk_latest}/build/cmake/android.toolchain.cmake")
                    set(XER_ANDROID_NDK "${_xer_ndk_latest}")
                    break()
                endif()
            endif()
        endif()
    endforeach()
endif()

if(NOT XER_ANDROID_NDK OR NOT EXISTS "${XER_ANDROID_NDK}/build/cmake/android.toolchain.cmake")
    message(FATAL_ERROR
        "XerClangAndroid: Android NDK not found. Pass -DXER_ANDROID_NDK=<ndk root> "
        "or install one with sdkmanager. ABI=${XER_ANDROID_ABI}")
endif()

file(TO_CMAKE_PATH "${XER_ANDROID_NDK}" XER_ANDROID_NDK)

# Inputs consumed by the official NDK toolchain. Keep both spellings in sync:
# ANDROID_* is the upstream contract, XER_ANDROID_* is the stable project cache
# interface used by tools/build-deps/native.
set(ANDROID_ABI "${XER_ANDROID_ABI}" CACHE STRING "Android ABI" FORCE)
set(ANDROID_PLATFORM "android-${XER_ANDROID_API}" CACHE STRING "Android API" FORCE)
set(ANDROID_NDK "${XER_ANDROID_NDK}" CACHE PATH "Android NDK" FORCE)
set(ANDROID_STL "c++_static" CACHE STRING "Android C++ runtime" FORCE)

# try_compile creates a fresh project/cache. Forward both spelling families or
# compiler ABI detection would re-enter this toolchain without its inputs.
set(CMAKE_TRY_COMPILE_PLATFORM_VARIABLES
    XER_ANDROID_ABI XER_ANDROID_API XER_ANDROID_NDK
    ANDROID_ABI ANDROID_PLATFORM ANDROID_NDK ANDROID_STL
    CACHE INTERNAL "Android toolchain variables forwarded to try-compile" FORCE)

include("${XER_ANDROID_NDK}/build/cmake/android.toolchain.cmake")

# XER dependency policy: static, position-independent archives, no dependency
# tests/tools unless the upstream project still emits them.
set(CMAKE_POSITION_INDEPENDENT_CODE ON CACHE BOOL "Build position-independent code" FORCE)
set(CMAKE_C_FLAGS_INIT "${CMAKE_C_FLAGS_INIT} -fPIC -fvisibility=hidden")
set(CMAKE_CXX_FLAGS_INIT "${CMAKE_CXX_FLAGS_INIT} -fPIC -fvisibility=hidden -fvisibility-inlines-hidden")

# Export canonical target triple/compiler locations for helper configure
# scripts and for logs. CMake's NDK toolchain computes these internally but
# does not present one stable public spelling on every CMake version.
if(ANDROID_ABI STREQUAL "arm64-v8a")
    set(XER_ANDROID_TRIPLE "aarch64-linux-android" CACHE INTERNAL "")
    set(XER_ANDROID_COMPILER_TRIPLE "aarch64-linux-android" CACHE INTERNAL "")
    set(XER_ANDROID_ARCH "arm64" CACHE INTERNAL "")
elseif(ANDROID_ABI STREQUAL "armeabi-v7a")
    set(XER_ANDROID_TRIPLE "arm-linux-androideabi" CACHE INTERNAL "")
    set(XER_ANDROID_COMPILER_TRIPLE "armv7a-linux-androideabi" CACHE INTERNAL "")
    set(XER_ANDROID_ARCH "arm" CACHE INTERNAL "")
elseif(ANDROID_ABI STREQUAL "x86_64")
    set(XER_ANDROID_TRIPLE "x86_64-linux-android" CACHE INTERNAL "")
    set(XER_ANDROID_COMPILER_TRIPLE "x86_64-linux-android" CACHE INTERNAL "")
    set(XER_ANDROID_ARCH "x86_64" CACHE INTERNAL "")
else()
    set(XER_ANDROID_TRIPLE "i686-linux-android" CACHE INTERNAL "")
    set(XER_ANDROID_COMPILER_TRIPLE "i686-linux-android" CACHE INTERNAL "")
    set(XER_ANDROID_ARCH "x86" CACHE INTERNAL "")
endif()

message(STATUS "XerClangAndroid: abi=${ANDROID_ABI} api=${XER_ANDROID_API} ndk=${XER_ANDROID_NDK} triple=${XER_ANDROID_TRIPLE}")
