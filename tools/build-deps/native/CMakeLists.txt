# Android native dependency superbuild for XER JNI.
#
# Installs one self-contained prefix per ABI:
#   third_party/prefix-native/<abi>/{include,lib,lib/pkgconfig}
#
# This is intentionally separate from tools/build-deps (the Windows clang-cl
# superbuild). Every archive here is cross-compiled by the Android NDK Clang
# toolchain through cmake/toolchain/XerClangAndroid.cmake.
#
# Usage:
#   cmake -S tools/build-deps/native -B third_party/.build-native-arm64 \
#         -G Ninja -DXER_ANDROID_ABI=arm64-v8a
#   cmake --build third_party/.build-native-arm64

cmake_minimum_required(VERSION 3.22.1)
project(xer-android-native-deps NONE)

include(ExternalProject)

get_filename_component(XER_REPO "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)

if(NOT XER_ANDROID_ABI)
    message(FATAL_ERROR "pass -DXER_ANDROID_ABI=<arm64-v8a|armeabi-v7a|x86|x86_64>")
endif()
if(NOT XER_ANDROID_ABI MATCHES "^(arm64-v8a|armeabi-v7a|x86|x86_64)$")
    message(FATAL_ERROR "unsupported XER_ANDROID_ABI='${XER_ANDROID_ABI}'")
endif()
if(NOT XER_ANDROID_API)
    set(XER_ANDROID_API 26)
endif()

foreach(_candidate IN ITEMS
        "${XER_ANDROID_NDK}"
        "$ENV{ANDROID_NDK_HOME}"
        "$ENV{ANDROID_NDK_ROOT}"
        "$ENV{ANDROID_NDK}")
    if(_candidate AND EXISTS "${_candidate}/build/cmake/android.toolchain.cmake")
        set(XER_ANDROID_NDK "${_candidate}")
        break()
    endif()
endforeach()
if(NOT XER_ANDROID_NDK)
    foreach(_sdk IN ITEMS "$ENV{ANDROID_HOME}" "$ENV{ANDROID_SDK_ROOT}")
        if(_sdk AND EXISTS "${_sdk}/ndk")
            file(GLOB _ndk_versions LIST_DIRECTORIES true "${_sdk}/ndk/*")
            if(_ndk_versions)
                list(SORT _ndk_versions COMPARE NATURAL ORDER DESCENDING)
                list(GET _ndk_versions 0 _ndk_latest)
                if(EXISTS "${_ndk_latest}/build/cmake/android.toolchain.cmake")
                    set(XER_ANDROID_NDK "${_ndk_latest}")
                    break()
                endif()
            endif()
        endif()
    endforeach()
endif()
if(NOT XER_ANDROID_NDK)
    message(FATAL_ERROR "Android NDK not found; pass -DXER_ANDROID_NDK=<path> or use sdkmanager")
endif()
file(TO_CMAKE_PATH "${XER_ANDROID_NDK}" XER_ANDROID_NDK)

if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
    set(XER_ANDROID_HOST_TAG linux-x86_64)
elseif(CMAKE_HOST_SYSTEM_NAME STREQUAL "Darwin")
    set(XER_ANDROID_HOST_TAG darwin-x86_64)
elseif(CMAKE_HOST_SYSTEM_NAME STREQUAL "Windows")
    set(XER_ANDROID_HOST_TAG windows-x86_64)
else()
    message(FATAL_ERROR "unsupported host ${CMAKE_HOST_SYSTEM_NAME} for Android native deps")
endif()
set(XER_ANDROID_LLVM_BIN "${XER_ANDROID_NDK}/toolchains/llvm/prebuilt/${XER_ANDROID_HOST_TAG}/bin")
if(NOT EXISTS "${XER_ANDROID_LLVM_BIN}")
    message(FATAL_ERROR "NDK LLVM bin not found at ${XER_ANDROID_LLVM_BIN}")
endif()
get_filename_component(XER_ANDROID_SYSROOT "${XER_ANDROID_LLVM_BIN}/../sysroot" ABSOLUTE)

if(XER_ANDROID_ABI STREQUAL "arm64-v8a")
    set(XER_ANDROID_HOST_TRIPLE aarch64-linux-android)
    set(XER_ANDROID_COMPILER_TRIPLE aarch64-linux-android)
    set(XER_ANDROID_ARCH arm64)
elseif(XER_ANDROID_ABI STREQUAL "armeabi-v7a")
    set(XER_ANDROID_HOST_TRIPLE arm-linux-androideabi)
    set(XER_ANDROID_COMPILER_TRIPLE armv7a-linux-androideabi)
    set(XER_ANDROID_ARCH arm)
elseif(XER_ANDROID_ABI STREQUAL "x86_64")
    set(XER_ANDROID_HOST_TRIPLE x86_64-linux-android)
    set(XER_ANDROID_COMPILER_TRIPLE x86_64-linux-android)
    set(XER_ANDROID_ARCH x86_64)
else()
    set(XER_ANDROID_HOST_TRIPLE i686-linux-android)
    set(XER_ANDROID_COMPILER_TRIPLE i686-linux-android)
    set(XER_ANDROID_ARCH x86)
endif()

set(XER_NATIVE_PREFIX_ROOT "${XER_REPO}/third_party/prefix-native" CACHE PATH
    "Root of Android dependency prefixes")
set(XER_NATIVE_PREFIX "${XER_NATIVE_PREFIX_ROOT}/${XER_ANDROID_ABI}")
# Generate a per-superbuild toolchain shim with the ABI/API/NDK values inlined.
# CMake compiler-detection try-projects re-read the toolchain in a fresh scope;
# values passed only as cache entries do not reliably survive that re-entry.
set(XER_ANDROID_TOOLCHAIN_FILE "${CMAKE_BINARY_DIR}/XerClangAndroid-generated.cmake")
file(WRITE "${XER_ANDROID_TOOLCHAIN_FILE}"
"set(XER_ANDROID_ABI \"${XER_ANDROID_ABI}\")\n"
"set(XER_ANDROID_API \"${XER_ANDROID_API}\")\n"
"set(XER_ANDROID_NDK \"${XER_ANDROID_NDK}\")\n"
"include(\"${XER_REPO}/cmake/toolchain/XerClangAndroid.cmake\")\n")
file(MAKE_DIRECTORY "${XER_NATIVE_PREFIX}/include" "${XER_NATIVE_PREFIX}/lib")

if(NOT XER_NATIVE_JOBS)
    include(ProcessorCount)
    ProcessorCount(_cpu_count)
    if(_cpu_count EQUAL 0)
        set(_cpu_count 2)
    endif()
    set(XER_NATIVE_JOBS ${_cpu_count})
endif()
find_program(XER_MAKE_PROGRAM NAMES gmake make REQUIRED)

message(STATUS "Android native deps: abi=${XER_ANDROID_ABI} api=${XER_ANDROID_API}")
message(STATUS "Android native deps: prefix=${XER_NATIVE_PREFIX}")
message(STATUS "Android native deps: ndk=${XER_ANDROID_NDK}")

# CMake-native dependency helper. Defines are plain NAME=VALUE entries.
function(xer_android_cmake_dep name)
    cmake_parse_arguments(D "" "TAG;URL;URL_HASH;SOURCE_SUBDIR" "GIT;DEFINES;PATCH" ${ARGN})
    set(_defines "")
    foreach(_define IN LISTS D_DEFINES)
        list(APPEND _defines "-D${_define}")
    endforeach()

    if(D_URL)
        set(_download URL "${D_URL}" DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
        if(D_URL_HASH)
            list(APPEND _download URL_HASH "${D_URL_HASH}")
        endif()
    else()
        set(_download
            GIT_REPOSITORY "${D_GIT}"
            GIT_TAG "${D_TAG}"
            GIT_SHALLOW TRUE
            GIT_PROGRESS TRUE
            GIT_SUBMODULES "")
    endif()

    set(_patch "")
    if(D_PATCH)
        set(_patch PATCH_COMMAND ${D_PATCH})
    endif()
    set(_source_subdir "")
    if(D_SOURCE_SUBDIR)
        set(_source_subdir SOURCE_SUBDIR "${D_SOURCE_SUBDIR}")
    endif()

    ExternalProject_Add(${name}
        ${_download}
        PREFIX "${CMAKE_BINARY_DIR}/ep/${name}"
        INSTALL_DIR "${XER_NATIVE_PREFIX}"
        ${_patch}
        CMAKE_GENERATOR Ninja
        ${_source_subdir}
        CMAKE_ARGS
            "-DCMAKE_TOOLCHAIN_FILE=${XER_ANDROID_TOOLCHAIN_FILE}"
            "-DXER_ANDROID_ABI=${XER_ANDROID_ABI}"
            "-DXER_ANDROID_API=${XER_ANDROID_API}"
            "-DXER_ANDROID_NDK=${XER_ANDROID_NDK}"
            "-DCMAKE_BUILD_TYPE=Release"
            "-DCMAKE_INSTALL_PREFIX=${XER_NATIVE_PREFIX}"
            "-DCMAKE_PREFIX_PATH=${XER_NATIVE_PREFIX}"
            "-DCMAKE_FIND_ROOT_PATH=${XER_NATIVE_PREFIX}"
            "-DCMAKE_POLICY_DEFAULT_CMP0074=NEW"
            "-DCMAKE_POSITION_INDEPENDENT_CODE=ON"
            "-DBUILD_SHARED_LIBS=OFF"
            "-DCMAKE_POLICY_VERSION_MINIMUM=3.5"
            "-DXER_DEPS_PREFIX=${XER_NATIVE_PREFIX}"
            ${_defines}
        LOG_CONFIGURE TRUE LOG_BUILD TRUE LOG_INSTALL TRUE
    )
endfunction()

# Autotools dependency helper for libraries whose upstream CMake support is
# absent or less complete than their configure build (x264/LAME).
function(xer_android_autotools_dep name)
    cmake_parse_arguments(D "" "TAG;URL;URL_HASH" "GIT;EXTRA_ARGS" ${ARGN})
    if(D_URL)
        set(_download URL "${D_URL}" DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
        if(D_URL_HASH)
            list(APPEND _download URL_HASH "${D_URL_HASH}")
        endif()
    else()
        set(_download
            GIT_REPOSITORY "${D_GIT}"
            GIT_TAG "${D_TAG}"
            GIT_SHALLOW TRUE
            GIT_PROGRESS TRUE
            GIT_SUBMODULES "")
    endif()
    string(REPLACE ";" " " _extra "${D_EXTRA_ARGS}")
    ExternalProject_Add(${name}
        ${_download}
        PREFIX "${CMAKE_BINARY_DIR}/ep/${name}"
        INSTALL_DIR "${XER_NATIVE_PREFIX}"
        CONFIGURE_COMMAND "${CMAKE_COMMAND}"
            "-DSOURCE_DIR=<SOURCE_DIR>"
            "-DBINARY_DIR=<BINARY_DIR>"
            "-DPREFIX=${XER_NATIVE_PREFIX}"
            "-DLLVM_BIN=${XER_ANDROID_LLVM_BIN}"
            "-DCOMPILER_TRIPLE=${XER_ANDROID_COMPILER_TRIPLE}"
            "-DHOST_TRIPLE=${XER_ANDROID_HOST_TRIPLE}"
            "-DAPI=${XER_ANDROID_API}"
            "-DEXTRA_ARGS=${_extra}"
            -P "${CMAKE_CURRENT_LIST_DIR}/cmake/ConfigureAutotoolsAndroid.cmake"
        BUILD_COMMAND "${XER_MAKE_PROGRAM}" -j${XER_NATIVE_JOBS}
        INSTALL_COMMAND "${XER_MAKE_PROGRAM}" install
        LOG_CONFIGURE TRUE LOG_BUILD TRUE LOG_INSTALL TRUE
    )
endfunction()

# Meson dependency helper. The Meson script performs compile and install in
# the configure step because Meson already owns the correct cross-file state.
function(xer_android_meson_dep name)
    cmake_parse_arguments(D "" "TAG;URL;URL_HASH" "GIT;OPTIONS;PATCH" ${ARGN})
    if(D_URL)
        set(_download URL "${D_URL}" DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
        if(D_URL_HASH)
            list(APPEND _download URL_HASH "${D_URL_HASH}")
        endif()
    else()
        set(_download
            GIT_REPOSITORY "${D_GIT}"
            GIT_TAG "${D_TAG}"
            GIT_SHALLOW TRUE
            GIT_PROGRESS TRUE
            GIT_SUBMODULES "")
    endif()
    set(_opts_file "${CMAKE_BINARY_DIR}/ep/${name}-mesonopts.txt")
    string(REPLACE ";" "\n" _opt_lines "${D_OPTIONS}")
    file(WRITE "${_opts_file}" "${_opt_lines}\n")
    set(_patch "")
    if(D_PATCH)
        set(_patch PATCH_COMMAND ${D_PATCH})
    endif()
    ExternalProject_Add(${name}
        ${_download}
        PREFIX "${CMAKE_BINARY_DIR}/ep/${name}"
        INSTALL_DIR "${XER_NATIVE_PREFIX}"
        ${_patch}
        CONFIGURE_COMMAND "${CMAKE_COMMAND}"
            "-DSOURCE_DIR=<SOURCE_DIR>"
            "-DBINARY_DIR=<BINARY_DIR>"
            "-DPREFIX=${XER_NATIVE_PREFIX}"
            "-DLLVM_BIN=${XER_ANDROID_LLVM_BIN}"
            "-DCOMPILER_TRIPLE=${XER_ANDROID_COMPILER_TRIPLE}"
            "-DHOST_TRIPLE=${XER_ANDROID_HOST_TRIPLE}"
            "-DAPI=${XER_ANDROID_API}"
            "-DSYSROOT=${XER_ANDROID_SYSROOT}"
            "-DABI=${XER_ANDROID_ABI}"
            "-DMESON_OPTIONS_FILE=${_opts_file}"
            -P "${CMAKE_CURRENT_LIST_DIR}/cmake/ConfigureMesonAndroid.cmake"
        BUILD_COMMAND "${CMAKE_COMMAND}" -E true
        INSTALL_COMMAND "${CMAKE_COMMAND}" -E true
        LOG_CONFIGURE TRUE
    )
endfunction()

# Required C++ foundation libraries. Abseil and range-v3 are hard XER API
# dependencies; re2 unlocks the complete extended NodeGraph operation catalog.
xer_android_cmake_dep(abseil
    GIT https://github.com/abseil/abseil-cpp.git
    TAG 20250127.1
    DEFINES ABSL_BUILD_TESTING=OFF ABSL_PROPAGATE_CXX_STD=ON
)

xer_android_cmake_dep(range-v3
    GIT https://github.com/ericniebler/range-v3.git
    TAG 0.12.0
    DEFINES RANGE_V3_TESTS=OFF RANGE_V3_EXAMPLES=OFF RANGE_V3_DOCS=OFF
            RANGE_V3_PERF=OFF RANGE_V3_HEADER_CHECKS=OFF
)

xer_android_cmake_dep(re2
    GIT https://github.com/google/re2.git
    TAG 2024-07-02
    DEFINES RE2_BUILD_TESTING=OFF CMAKE_CXX_STANDARD=17
)
ExternalProject_Add_StepDependencies(re2 configure abseil)

# Portable dependency matrix copied from tools/build-deps/CMakeLists.txt.
# CUDA/cuDNN, nv-codec-headers, Direct3D/d3d, Windows shims, and vendor
# desktop-GPU SDKs are intentionally excluded from the NDK build.
include("${CMAKE_CURRENT_LIST_DIR}/libraries-core.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/libraries-media.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/libraries-graphics.cmake")

# Xiph audio codec libraries used by the FFmpeg compressed-audio backend.
xer_android_cmake_dep(libogg
    GIT https://github.com/xiph/ogg.git
    TAG v1.3.6
    DEFINES BUILD_TESTING=OFF INSTALL_DOCS=OFF
)

xer_android_cmake_dep(libvorbis
    GIT https://github.com/xiph/vorbis.git
    TAG v1.3.7
    DEFINES BUILD_TESTING=OFF
)
ExternalProject_Add_StepDependencies(libvorbis configure libogg)

xer_android_cmake_dep(opus
    GIT https://github.com/xiph/opus.git
    TAG v1.5.2
    DEFINES OPUS_BUILD_PROGRAMS=OFF OPUS_BUILD_TESTING=OFF
)

# LAME supplies the production-quality MP3 encoder backend used through
# FFmpeg's libmp3lame encoder.
ExternalProject_Add(lame
    URL https://downloads.sourceforge.net/project/lame/lame/3.100/lame-3.100.tar.gz
    URL_HASH SHA256=ddfe36cab873794038ae2c1210557ad34857a4b6bdc515785d1da9e175b1da1e
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    PREFIX "${CMAKE_BINARY_DIR}/ep/lame"
    INSTALL_DIR "${XER_NATIVE_PREFIX}"
    CONFIGURE_COMMAND "${CMAKE_COMMAND}"
        "-DSOURCE_DIR=<SOURCE_DIR>"
        "-DBINARY_DIR=<BINARY_DIR>"
        "-DPREFIX=${XER_NATIVE_PREFIX}"
        "-DLLVM_BIN=${XER_ANDROID_LLVM_BIN}"
        "-DCOMPILER_TRIPLE=${XER_ANDROID_COMPILER_TRIPLE}"
        "-DHOST_TRIPLE=${XER_ANDROID_HOST_TRIPLE}"
        "-DAPI=${XER_ANDROID_API}"
        "-DEXTRA_ARGS=--disable-frontend"
        -P "${CMAKE_CURRENT_LIST_DIR}/cmake/ConfigureAutotoolsAndroid.cmake"
    BUILD_COMMAND "${XER_MAKE_PROGRAM}" -j${XER_NATIVE_JOBS}
    INSTALL_COMMAND "${XER_MAKE_PROGRAM}" install
    LOG_CONFIGURE TRUE LOG_BUILD TRUE LOG_INSTALL TRUE
)

# ICU host tools. Cross-compiling ICU is a two-stage build: the target build
# invokes genrb/pkgdata/icupkg from a host build. The host build is never
# installed into prefix-native.
set(ICU_URL https://github.com/unicode-org/icu/releases/download/release-77-1/icu4c-77_1-src.tgz)
set(ICU_SHA256 588e431f77327c39031ffbb8843c0e3bc122c211374485fa87dc5f3faff24061)
set(ICU_HOST_BINARY_DIR "${CMAKE_BINARY_DIR}/ep/icu-host/src/icu-host-build")

ExternalProject_Add(icu-host
    URL "${ICU_URL}"
    URL_HASH SHA256=${ICU_SHA256}
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    PREFIX "${CMAKE_BINARY_DIR}/ep/icu-host"
    CONFIGURE_COMMAND "${CMAKE_COMMAND}"
        "-DSOURCE_DIR=<SOURCE_DIR>"
        "-DBINARY_DIR=<BINARY_DIR>"
        -P "${CMAKE_CURRENT_LIST_DIR}/cmake/ConfigureIcuHost.cmake"
    BUILD_COMMAND "${XER_MAKE_PROGRAM}" -j${XER_NATIVE_JOBS}
    INSTALL_COMMAND "${CMAKE_COMMAND}" -E true
    LOG_CONFIGURE TRUE LOG_BUILD TRUE
)

ExternalProject_Add(icu
    URL "${ICU_URL}"
    URL_HASH SHA256=${ICU_SHA256}
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    PREFIX "${CMAKE_BINARY_DIR}/ep/icu"
    INSTALL_DIR "${XER_NATIVE_PREFIX}"
    CONFIGURE_COMMAND "${CMAKE_COMMAND}"
        "-DSOURCE_DIR=<SOURCE_DIR>"
        "-DBINARY_DIR=<BINARY_DIR>"
        "-DCROSS_BUILD=${ICU_HOST_BINARY_DIR}"
        "-DPREFIX=${XER_NATIVE_PREFIX}"
        "-DLLVM_BIN=${XER_ANDROID_LLVM_BIN}"
        "-DCOMPILER_TRIPLE=${XER_ANDROID_COMPILER_TRIPLE}"
        "-DHOST_TRIPLE=${XER_ANDROID_HOST_TRIPLE}"
        "-DAPI=${XER_ANDROID_API}"
        -P "${CMAKE_CURRENT_LIST_DIR}/cmake/ConfigureIcuAndroid.cmake"
    BUILD_COMMAND "${XER_MAKE_PROGRAM}" -j${XER_NATIVE_JOBS}
    INSTALL_COMMAND "${XER_MAKE_PROGRAM}" install
    LOG_CONFIGURE TRUE LOG_BUILD TRUE LOG_INSTALL TRUE
)
ExternalProject_Add_StepDependencies(icu configure icu-host)

# FFmpeg n7.1.1 with the XER libavxersocket patch. Keep the full library set:
# the JNI layer is a general src/ API bridge, not an app-specific media shim.
ExternalProject_Add(ffmpeg
    GIT_REPOSITORY https://github.com/FFmpeg/FFmpeg.git
    GIT_TAG n7.1.1
    GIT_SHALLOW TRUE
    GIT_PROGRESS TRUE
    PREFIX "${CMAKE_BINARY_DIR}/ep/ffmpeg"
    INSTALL_DIR "${XER_NATIVE_PREFIX}"
    PATCH_COMMAND "${CMAKE_COMMAND}"
        "-DSRC=<SOURCE_DIR>"
        "-DPATCH_DIR=${XER_REPO}/tools/build-deps/ffmpeg-xersocket"
        -P "${XER_REPO}/cmake/deps/EpFfmpegXerSocket.cmake"
    CONFIGURE_COMMAND "${CMAKE_COMMAND}"
        "-DSOURCE_DIR=<SOURCE_DIR>"
        "-DBINARY_DIR=<BINARY_DIR>"
        "-DPREFIX=${XER_NATIVE_PREFIX}"
        "-DSYSROOT=${XER_ANDROID_SYSROOT}"
        "-DLLVM_BIN=${XER_ANDROID_LLVM_BIN}"
        "-DCOMPILER_TRIPLE=${XER_ANDROID_COMPILER_TRIPLE}"
        "-DHOST_TRIPLE=${XER_ANDROID_HOST_TRIPLE}"
        "-DAPI=${XER_ANDROID_API}"
        "-DARCH=${XER_ANDROID_ARCH}"
        -P "${CMAKE_CURRENT_LIST_DIR}/cmake/ConfigureFfmpegAndroid.cmake"
    BUILD_COMMAND "${XER_MAKE_PROGRAM}" -j${XER_NATIVE_JOBS}
    INSTALL_COMMAND "${XER_MAKE_PROGRAM}" install
    LOG_PATCH TRUE LOG_CONFIGURE TRUE LOG_BUILD TRUE LOG_INSTALL TRUE
)
ExternalProject_Add_StepDependencies(ffmpeg configure
    zlib libxml2 openssl x264 x265 lame opus libogg libvorbis libwebp libaom
    openjpeg freetype fontconfig harfbuzz SDL2)

# V8 14.9 Android monoliths. NativeScript's pinned release is used because
# the Android V8 matrix requires separate architecture-capable build hosts
# (notably ia32 for 32-bit ABIs) and 90-145 minute compile jobs per ABI.
# The artifacts are hash-pinned and installed through the same prefix-native
# dependency boundary as the source-built libraries.
set(XER_V8_VERSION 14.9.207.39)
set(XER_V8_RELEASE "v8-14.9.207.39-12")
if(XER_ANDROID_ABI STREQUAL "arm64-v8a")
    set(XER_V8_HASH SHA256=b7877ccc54cfd04a9885f973f9373153bd2a0829ff1df4261be85109a9eced82)
elseif(XER_ANDROID_ABI STREQUAL "armeabi-v7a")
    set(XER_V8_HASH SHA256=51b8b8d228e85da7fe5f9c4ea478add117d962f84f8568eccc7daf5973fe958e)
elseif(XER_ANDROID_ABI STREQUAL "x86_64")
    set(XER_V8_HASH SHA256=3af5fcbd2423870e46f8875ee8385d9bc88b31686b2328f28b8b84dc42d81614)
else()
    set(XER_V8_HASH SHA256=18ad388adcd7bb2afc2318a7e0658ae7a591b23080a4c6dc5c51d4d906c64dfc)
endif()
ExternalProject_Add(v8
    URL "https://github.com/NativeScript/v8-buildscripts/releases/download/${XER_V8_RELEASE}/v8-${XER_V8_VERSION}-android-${XER_ANDROID_ABI}.tar.gz"
    URL_HASH "${XER_V8_HASH}"
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    PREFIX "${CMAKE_BINARY_DIR}/ep/v8"
    INSTALL_DIR "${XER_NATIVE_PREFIX}"
    CONFIGURE_COMMAND "${CMAKE_COMMAND}" -E true
    BUILD_COMMAND "${CMAKE_COMMAND}" -E true
    INSTALL_COMMAND "${CMAKE_COMMAND}"
        "-DSOURCE_DIR=<SOURCE_DIR>"
        "-DPREFIX=${XER_NATIVE_PREFIX}"
        "-DABI=${XER_ANDROID_ABI}"
        -P "${CMAKE_CURRENT_LIST_DIR}/cmake/InstallV8Android.cmake"
    LOG_DOWNLOAD TRUE LOG_INSTALL TRUE
)

# Convenience aggregate for scripts that want a stable target name.
add_custom_target(prefix-native ALL)
add_dependencies(prefix-native
    abseil range-v3 re2 icu
    zlib fmt jsoncpp libpng libjpeg-turbo zstd lz4 libuv brotli xz bzip2 expat
    libxml2 libwebp libtiff imath openexr freetype harfbuzz yaml-cpp sqlite3 pugixml
    libarchive cereal eigen3 mimalloc fxdiv fp16 pthreadpool openssl curl
    libzmq x265 x264 libyuv lame mpg123 libdeflate openjpeg openjph fftw3
    assimp libaom libavif jxrlib jbig2dec libraw mupdf libogg libvorbis opus
    fontconfig pixman cairo SDL2 vulkan-headers vulkan-utility-libraries
    spirv-headers spirv-tools glslang ggml skia
    ffmpeg v8)
