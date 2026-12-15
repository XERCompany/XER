# build-deps — CMake-native superbuild for all XER third-party libraries.
#
# Everything installs into <repo>/third_party/prefix (include/ + lib/), the
# single prefix the main project consumes through cmake/deps/xersync_deps.cmake.
#
# Dependency classes:
#   cmake-native  — ExternalProject with the XerClangCl toolchain file
#   gn/ninja      — skia, v8          (ToolchainGN.cmake)
#   configure/make — ffmpeg, icu      (ToolchainAutomake.cmake)
#
# Prerequisite: powershell -File Install.ps1   (toolchains)
# Usage:
#   cmake -S tools/build-deps -B third_party/.build-deps -G Ninja
#   cmake --build third_party/.build-deps            # everything
#   cmake --build third_party/.build-deps --target zlib

cmake_minimum_required(VERSION 3.21)
project(xer-build-deps NONE)

include(ExternalProject)

get_filename_component(XER_REPO "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(XER_PREFIX      "${XER_REPO}/third_party/prefix")
set(XER_TOOLCHAINS  "${XER_REPO}/third_party/toolchains")
set(XER_TOOLCHAIN_FILE "${XER_REPO}/cmake/toolchain/XerClangCl.cmake")

list(APPEND CMAKE_MODULE_PATH "${XER_REPO}/cmake/toolchain")
include(ToolchainGN)
include(ToolchainAutomake)

file(MAKE_DIRECTORY "${XER_PREFIX}/include" "${XER_PREFIX}/lib")

# Ninja + clang must be resolvable for every sub-build.
file(TO_NATIVE_PATH "${XER_TOOLCHAINS}/ninja" _ninja_dir)
file(TO_NATIVE_PATH "${XER_TOOLCHAINS}/llvm-project/bin" _llvm_bin)
set(XER_BUILD_ENV "PATH=${_ninja_dir};${_llvm_bin};$ENV{PATH}")

set(_ninja_exe "${XER_TOOLCHAINS}/ninja/ninja.exe")
if(NOT EXISTS "${_ninja_exe}")
    set(_ninja_exe ninja)  # hope for PATH; Install.ps1 is the supported path
endif()

# ep_cmake(<name> GIT <url> TAG <ref> [DEFINES <defs...>] [SOURCE_SUBDIR <dir>])
# One-liner for cmake-native deps: static, release, no tests, install to the
# shared prefix, clang-cl+xwin toolchain.
function(ep_cmake name)
    cmake_parse_arguments(E "" "TAG;SOURCE_SUBDIR" "GIT;DEFINES;PATCH;GIT_SUBMODULES" ${ARGN})
    set(_subdir_args "")
    if(E_SOURCE_SUBDIR)
        set(_subdir_args SOURCE_SUBDIR "${E_SOURCE_SUBDIR}")
    endif()
    set(_defines "")
    foreach(d IN LISTS E_DEFINES)
        list(APPEND _defines "-D${d}")
    endforeach()
    set(_submodules_args "")
    if(E_GIT_SUBMODULES)
        list(JOIN E_GIT_SUBMODULES " " _subs)
        set(_submodules_args GIT_SUBMODULES ${E_GIT_SUBMODULES})
    endif()
    ExternalProject_Add(${name}
        GIT_REPOSITORY "${E_GIT}"
        GIT_TAG "${E_TAG}"
        GIT_SHALLOW TRUE
        GIT_PROGRESS TRUE
        ${_subdir_args}
        ${_submodules_args}
        PREFIX "${CMAKE_BINARY_DIR}/ep/${name}"
        INSTALL_DIR "${XER_PREFIX}"
        CMAKE_GENERATOR Ninja
        CMAKE_GENERATOR_PLATFORM ""
        CMAKE_ARGS
            -DCMAKE_SYSTEM_VERSION=10.0
            "-DCMAKE_TOOLCHAIN_FILE=${XER_TOOLCHAIN_FILE}"
            -DCMAKE_BUILD_TYPE=Release
            -DBUILD_SHARED_LIBS=OFF
            -DBUILD_TESTING=OFF
            "-DCMAKE_INSTALL_PREFIX=${XER_PREFIX}"
            "-DCMAKE_MAKE_PROGRAM=${_ninja_exe}"
            ${_defines}
        BUILD_COMMAND "${CMAKE_COMMAND}" --build <BINARY_DIR>
        INSTALL_COMMAND "${CMAKE_COMMAND}" --install <BINARY_DIR>
        ${E_PATCH}
        LOG_CONFIGURE TRUE LOG_BUILD TRUE LOG_INSTALL TRUE
        USES_TERMINAL_DOWNLOAD TRUE USES_TERMINAL_UPDATE TRUE
    )
endfunction()

# ep_automake(<name> GIT <url> TAG <ref> CONF <flags...>)
# configure/make dependency driven through the busybox posix shim —
# no MSYS2 anywhere. CC is clang-cl (msvc output) or clang (gnu output)
# per library; flags arrive verbatim.
set(XER_SH "${XER_TOOLCHAINS}/posix/sh.exe")
set(XER_MAKE "${XER_TOOLCHAINS}/posix/make.exe")

function(ep_automake name)
    file(MAKE_DIRECTORY "C:/tmp")
    cmake_parse_arguments(E "" "TAG" "GIT;CONF" ${ARGN})
    file(TO_NATIVE_PATH "${XER_TOOLCHAINS}/posix" _posix)
    file(TO_NATIVE_PATH "${XER_TOOLCHAINS}/llvm-project/bin" _llvmbin)
    file(TO_CMAKE_PATH "${XER_TOOLCHAINS}/xwin" _xwin_fw)
    file(TO_CMAKE_PATH "${XER_TOOLCHAINS}/pkgconfig/pkg-config.exe" _pkgconf_fw)
    file(TO_CMAKE_PATH "${XER_PREFIX}" _prefix_fw)
    # configure scripts probe toolchains by executing them; clang-cl needs
    # llvm/bin on PATH for lld-link, busybox applets cover sed/awk/grep/...
    set(_env
        "PATH=${_posix};${_llvmbin};$ENV{PATH}"
        "CC=clang-cl"
        "AR=llvm-lib"
        "LD=lld-link"
        "CFLAGS=/winsysroot ${_xwin_fw}"
        "CXXFLAGS=/winsysroot ${_xwin_fw}"
    )
    string(REPLACE ";" "
" _env_lines "${_env}")
    # write per-dep env as a posix-shell export script the configure/make
    # steps source — quoting Windows paths inline is a losing game.
    set(_envsh "${CMAKE_BINARY_DIR}/ep/${name}-env.sh")
    file(WRITE "${_envsh}"
        "export PATH='${_posix}';'${_llvmbin}';$PATH
"
        "export CC=clang-cl
"
        "export AR=llvm-lib
"
        "export LD=lld-link
"
        "export CFLAGS='/winsysroot ${_xwin_fw}'
"
        "export CXXFLAGS='/winsysroot ${_xwin_fw}'
"
        "export PKG_CONFIG='${_pkgconf_fw}'
"
        "export PKG_CONFIG_PATH='${_prefix_fw}/lib/pkgconfig'
"
        "export PKG_CONFIG_LIBDIR='${_prefix_fw}/lib/pkgconfig'
"
    )
    string(REPLACE ";" " " _conf "${E_CONF}")
    set(_cfg "${CMAKE_BINARY_DIR}/ep/${name}-configure.sh")
    file(WRITE "${_cfg}"
        "#!/bin/sh
"
        ". '${_envsh}'
"
        "cd \"$1\" || exit 1
"
        "exec ./configure --prefix=${_prefix_fw} ${_conf}
"
    )
    ExternalProject_Add(${name}
        GIT_REPOSITORY "${E_GIT}"
        GIT_TAG "${E_TAG}"
        GIT_SHALLOW TRUE
        GIT_PROGRESS TRUE
        PREFIX "${CMAKE_BINARY_DIR}/ep/${name}"
        INSTALL_DIR "${XER_PREFIX}"
        CONFIGURE_COMMAND "${XER_SH}" "${_cfg}" <SOURCE_DIR>
        BUILD_COMMAND "${XER_SH}" -c ". '${_envsh}' && cd <SOURCE_DIR> && exec '${XER_MAKE}' -j8"
        INSTALL_COMMAND "${XER_SH}" -c ". '${_envsh}' && cd <SOURCE_DIR> && exec '${XER_MAKE}' install"
        LOG_CONFIGURE TRUE LOG_BUILD TRUE LOG_INSTALL TRUE
        USES_TERMINAL_DOWNLOAD TRUE USES_TERMINAL_UPDATE TRUE
        BUILD_IN_SOURCE TRUE
    )
endfunction()

# ffmpeg — autotools with native msvc support. Static split av* archives,
# no programs/tests/docs; system codec libraries from the prefix.
ep_automake(ffmpeg
    GIT https://github.com/FFmpeg/FFmpeg.git
    TAG n7.1.1
    CONF --toolchain=msvc --cc=clang-cl --arch=x86_64 --target-os=win64
         --enable-cross-compile
         --enable-static --disable-shared
         --disable-programs --disable-doc --disable-htmlpages
         --disable-manpages --disable-podpages --disable-txtpages
         --disable-ffplay --disable-ffprobe --disable-ffmpeg
         --enable-avutil --enable-avcodec --enable-avformat
         --enable-avdevice --enable-avfilter --enable-swscale --enable-swresample
         --enable-zlib --enable-libxml2
         --enable-libx265
         --enable-libopus --enable-libvorbis
         --enable-libwebp
         --enable-gpl --enable-version3 --enable-nonfree
)
ExternalProject_Add_StepDependencies(ffmpeg configure
    zlib libxml2 x265 opus libogg libvorbis libwebp)

# ---------------------------------------------------------------------------
# Base libraries — everything else depends on these. Order matters only for
# the deps that consume each other; ExternalProject DEPENDS wires that.
# ---------------------------------------------------------------------------

ep_cmake(zlib
    GIT https://github.com/madler/zlib.git
    TAG v1.3.1
)

ep_cmake(fmt
    GIT https://github.com/fmtlib/fmt.git
    TAG 11.2.0
    DEFINES FMT_DOC=OFF FMT_TEST=OFF
)

ep_cmake(jsoncpp
    GIT https://github.com/open-source-parsers/jsoncpp.git
    TAG 1.9.6
    DEFINES JSONCPP_WITH_TESTS=OFF JSONCPP_WITH_POST_BUILD_UNITTEST=OFF
            JSONCPP_WITH_PKGCONFIG_SUPPORT=OFF
)

ep_cmake(libpng
    GIT https://github.com/pnggroup/libpng.git
    TAG v1.6.47
    DEFINES PNG_TESTS=OFF PNG_SHARED=OFF "ZLIB_ROOT=${XER_PREFIX}"
    # zlib ships first — png configure probes it
)
ExternalProject_Add_StepDependencies(libpng configure zlib)

ep_cmake(libjpeg-turbo
    GIT https://github.com/libjpeg-turbo/libjpeg-turbo.git
    TAG 3.1.1
    DEFINES ENABLE_SHARED=OFF WITH_SIMD=ON
)

ep_cmake(zstd
    GIT https://github.com/facebook/zstd.git
    TAG v1.5.7
    SOURCE_SUBDIR build/cmake
    DEFINES ZSTD_BUILD_SHARED=OFF ZSTD_BUILD_PROGRAMS=OFF ZSTD_BUILD_TESTS=OFF
)

ep_cmake(lz4
    GIT https://github.com/lz4/lz4.git
    TAG v1.10.0
    SOURCE_SUBDIR build/cmake
    DEFINES LZ4_BUILD_CLI=OFF LZ4_BUILD_LEGACY_LZ4C=OFF BUILD_SHARED_LIBS=OFF
)

ep_cmake(abseil
    GIT https://github.com/abseil/abseil-cpp.git
    TAG 20250127.1
    DEFINES ABSL_BUILD_TESTING=OFF ABSL_PROPAGATE_CXX_STD=ON
            "ABSL_MSVC_STATIC_RUNTIME=OFF"
)

ep_cmake(libuv
    GIT https://github.com/libuv/libuv.git
    TAG v1.51.0
    DEFINES LIBUV_BUILD_TESTS=OFF LIBUV_BUILD_BENCH=OFF BUILD_TESTING=OFF
)

ep_cmake(brotli
    GIT https://github.com/google/brotli.git
    TAG v1.1.0
    DEFINES BROTLI_DISABLE_TESTS=ON BROTLI_SHARED_LIBS=OFF
)

ep_cmake(xz
    GIT https://github.com/tukaani-project/xz.git
    TAG v5.8.1
    DEFINES BUILD_SHARED_LIBS=OFF XZ_TOOL_XZ=OFF XZ_TOOL_XZDEC=OFF
            XZ_TOOL_LZMADEC=OFF XZ_TOOL_LZMAINFO=OFF XZ_TEST=OFF
)

ep_cmake(expat
    GIT https://github.com/libexpat/libexpat.git
    TAG R_2_7_1
    SOURCE_SUBDIR expat
    DEFINES EXPAT_BUILD_TESTS=OFF EXPAT_BUILD_EXAMPLES=OFF
            EXPAT_BUILD_TOOLS=OFF EXPAT_SHARED_LIBS=OFF
)

ep_cmake(libxml2
    GIT https://github.com/GNOME/libxml2.git
    TAG v2.13.8
    DEFINES LIBXML2_WITH_TESTS=OFF LIBXML2_WITH_PROGRAMS=OFF
            LIBXML2_WITH_PYTHON=OFF LIBXML2_WITH_LZMA=OFF LIBXML2_WITH_ZLIB=ON LIBXML2_WITH_ICONV=OFF
            "ZLIB_ROOT=${XER_PREFIX}"
)
ExternalProject_Add_StepDependencies(libxml2 configure zlib)

ep_cmake(libwebp
    GIT https://github.com/webmproject/libwebp.git
    TAG v1.6.0
    DEFINES WEBP_BUILD_ANIM_UTILS=OFF WEBP_BUILD_CWEBP=OFF WEBP_BUILD_DWEBP=OFF
            WEBP_BUILD_GIF2WEBP=OFF WEBP_BUILD_IMG2WEBP=OFF WEBP_BUILD_VWEBP=OFF
            WEBP_BUILD_WEBPINFO=OFF WEBP_BUILD_WEBPMUX=OFF WEBP_BUILD_EXTRAS=OFF
            WEBP_BUILD_LIBWEBPMUX=ON
)
ExternalProject_Add_StepDependencies(libwebp configure libpng libjpeg-turbo)

ep_cmake(libtiff
    GIT https://gitlab.com/libtiff/libtiff.git
    TAG v4.7.0
    DEFINES tiff-tests=OFF tiff-tools=OFF BUILD_SHARED_LIBS=OFF CMAKE_POLICY_VERSION_MINIMUM=3.5 lzma-static=ON "CMAKE_C_FLAGS=-DLZMA_API_STATIC" "CMAKE_CXX_FLAGS=-DLZMA_API_STATIC"
            "ZLIB_ROOT=${XER_PREFIX}"
)
ExternalProject_Add_StepDependencies(libtiff configure zlib libjpeg-turbo zstd xz)

ep_cmake(openexr
    GIT https://github.com/AcademySoftwareFoundation/openexr.git
    TAG v3.3.3
    DEFINES BUILD_TESTING=OFF OPENEXR_BUILD_TOOLS=OFF OPENEXR_BUILD_EXAMPLES=OFF
            BUILD_SHARED_LIBS=OFF OPENEXR_BUILD_PYTHON=OFF
            "CMAKE_C_FLAGS=/arch:AVX2" "CMAKE_CXX_FLAGS=/arch:AVX2"
)

ep_cmake(freetype
    GIT https://github.com/freetype/freetype.git
    TAG VER-2-13-3
    DEFINES FT_DISABLE_ZLIB=FALSE FT_REQUIRE_ZLIB=ON FT_REQUIRE_PNG=ON
            FT_DISABLE_HARFBUZZ=TRUE FT_DISABLE_BROTLI=TRUE
            "ZLIB_ROOT=${XER_PREFIX}" "PNG_ROOT=${XER_PREFIX}"
)
ExternalProject_Add_StepDependencies(freetype configure zlib libpng)

ep_cmake(x265
    GIT https://bitbucket.org/multicoreware/x265_git.git
    TAG 4.1
    SOURCE_SUBDIR source
    DEFINES ENABLE_SHARED=OFF ENABLE_CLI=OFF ENABLE_TESTS=OFF CMAKE_POLICY_VERSION_MINIMUM=3.5 "NASM_EXECUTABLE=${XER_TOOLCHAINS}/nasm/nasm.exe"
    PATCH PATCH_COMMAND "${XER_TOOLCHAINS}/posix/sed.exe" -i -e "/cmake_policy(SET CMP0025 OLD)/d" -e "/cmake_policy(SET CMP0054 OLD)/d" "<SOURCE_DIR>/source/CMakeLists.txt"
)


# --- codec/system libraries consumed by ffmpeg, skia and the project ---

ep_cmake(libzmq
    GIT https://github.com/zeromq/libzmq.git
    TAG v4.3.5
    DEFINES BUILD_TESTS=OFF WITH_PERF_TOOL=OFF ENABLE_CPACK=OFF
            BUILD_SHARED=OFF BUILD_STATIC=ON ZMQ_BUILD_TESTS=OFF
            CMAKE_POLICY_VERSION_MINIMUM=3.5
)

ep_cmake(opus
    GIT https://github.com/xiph/opus.git
    TAG v1.5.2
    DEFINES OPUS_BUILD_PROGRAMS=OFF OPUS_BUILD_TESTING=OFF CMAKE_POLICY_VERSION_MINIMUM=3.5 "CMAKE_C_FLAGS=/arch:AVX2"
)

ep_cmake(libogg
    GIT https://github.com/xiph/ogg.git
    TAG v1.3.6
    DEFINES BUILD_TESTING=OFF INSTALL_DOCS=OFF CMAKE_POLICY_VERSION_MINIMUM=3.5
)

ep_cmake(libvorbis
    GIT https://github.com/xiph/vorbis.git
    TAG v1.3.7
    DEFINES BUILD_TESTING=OFF CMAKE_POLICY_VERSION_MINIMUM=3.5
)
ExternalProject_Add_StepDependencies(libvorbis configure libogg)

# x264 — hand-written cmake build (cmake/deps/x264 overlaid onto the
# upstream tree): static 8+10-bit libx264 with nasm assembly, no posix shell.
ep_cmake(x264
    GIT https://code.videolan.org/videolan/x264.git
    TAG master
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" -E copy
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/x264/CMakeLists.txt"
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/x264/config.h"
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/x264/x264_config.h"
            "<SOURCE_DIR>/"
    DEFINES "NASM_EXECUTABLE=${XER_TOOLCHAINS}/nasm/nasm.exe"
)

# lame — hand-written cmake build (cmake/deps/lame overlaid): static
# libmp3lame, no autoconf/libtool anywhere.
ep_cmake(lame
    GIT https://github.com/lameproject/lame.git
    TAG master
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" -E copy
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/lame/CMakeLists.txt"
            "<SOURCE_DIR>/"
)

# --- wave 4: imaging/media/infrastructure libraries ---

ep_cmake(libdeflate
    GIT https://github.com/ebiggers/libdeflate.git
    TAG v1.24
    DEFINES LIBDEFLATE_BUILD_SHARED_LIB=OFF LIBDEFLATE_BUILD_GZIP=OFF
            LIBDEFLATE_BUILD_TESTS=OFF
)

ep_cmake(openjpeg
    GIT https://github.com/uclouvain/openjpeg.git
    TAG v2.5.3
    DEFINES BUILD_CODEC=OFF BUILD_TESTING=OFF BUILD_SHARED_LIBS=OFF
            CMAKE_POLICY_VERSION_MINIMUM=3.5
)
ExternalProject_Add_StepDependencies(openjpeg configure zlib libpng libtiff)

ep_cmake(openjph
    GIT https://github.com/aous72/OpenJPH.git
    TAG 0.21.4
    DEFINES OJPH_ENABLE_INTEL_SIMD=ON BUILD_TESTING=OFF OJPH_ENABLE_TIFF_SUPPORT=OFF OJPH_BUILD_EXECUTABLES=OFF
)

ep_cmake(fftw3
    GIT https://github.com/FFTW/fftw3.git
    TAG fftw-3.3.10
    DEFINES BUILD_TESTS=OFF DISABLE_FORTRAN=ON ENABLE_AVX2=ON CMAKE_POLICY_VERSION_MINIMUM=3.5
    PATCH PATCH_COMMAND "${XER_TOOLCHAINS}/posix/sed.exe" -i -e "s/target_compile_definitions (\${fftw3_lib} PRIVATE .bigobj)/target_compile_options(\${fftw3_lib} PRIVATE -bigobj)/" "<SOURCE_DIR>/CMakeLists.txt"
)


# vst3sdk — Steinberg VST3 host/plugin SDK (cmake-native)
ep_cmake(vst3sdk
    GIT https://github.com/steinbergmedia/vst3sdk.git
    TAG v3.8.0_build_66
    GIT_SUBMODULES base cmake pluginterfaces public.sdk
    DEFINES SMTG_ENABLE_VST3_PLUGIN_EXAMPLES=OFF SMTG_ENABLE_VST3_HOSTING_EXAMPLES=OFF
            SMTG_BUILD_SHARED_LIBS=OFF SMTG_ENABLE_VSTGUI_SUPPORT=OFF
)

# libvpl — Intel oneVPL video processing API dispatcher
ep_cmake(libvpl
    GIT https://github.com/intel/libvpl.git
    TAG v2.15.0
    DEFINES BUILD_SHARED_LIBS=OFF VPL_BUILD_EXAMPLES=OFF
)

# ---------------------------------------------------------------------------
# gn/automake libraries — wired through the toolchain helper modules.
# These entries are the heavyweights (v8/skia/ffmpeg/icu) and consume the
# system base libraries above instead of their bundled copies.
# ---------------------------------------------------------------------------
# (entries land here as they are validated — see ToolchainGN.cmake /
#  ToolchainAutomake.cmake; base libs are already consumable through
#  ${XER_PREFIX})
