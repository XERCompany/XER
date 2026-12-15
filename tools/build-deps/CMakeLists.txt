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
    set(_configure_source "<SOURCE_DIR>")
    if(E_SOURCE_SUBDIR)
        set(_subdir_args SOURCE_SUBDIR "${E_SOURCE_SUBDIR}")
        set(_configure_source "<SOURCE_DIR>/${E_SOURCE_SUBDIR}")
    endif()
    set(_defines "")
    foreach(d IN LISTS E_DEFINES)
        list(APPEND _defines "-D${d}")
    endforeach()
    set(_defines_file "${CMAKE_BINARY_DIR}/ep/${name}-defines.cmake")
    string(REPLACE ";" "
" _defines_lines "${_defines}")
    file(WRITE "${_defines_file}" "${_defines_lines}")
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
        CONFIGURE_COMMAND "${CMAKE_COMMAND}"
            "-DNASM_DIR=${XER_TOOLCHAINS}/nasm"
            "-DNINJA_DIR=${XER_TOOLCHAINS}/ninja"
            "-DLLVM_BIN=${XER_TOOLCHAINS}/llvm-project/bin"
            "-DCMAKE_COMMAND=${CMAKE_COMMAND}"
            "-DTOOLCHAIN_FILE=${XER_TOOLCHAIN_FILE}"
            "-DINSTALL_PREFIX=${XER_PREFIX}"
            "-DNINJA_EXE=${_ninja_exe}"
            "-DSOURCE_DIR=${_configure_source}"
            "-DBINARY_DIR=<BINARY_DIR>"
            "-DDEFINES=${_defines_file}"
            -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpConfigure.cmake"
        BUILD_COMMAND "${CMAKE_COMMAND}" --build <BINARY_DIR>
        INSTALL_COMMAND "${CMAKE_COMMAND}" --install <BINARY_DIR>
        ${E_PATCH}
        LOG_CONFIGURE TRUE LOG_BUILD TRUE LOG_INSTALL TRUE
        USES_TERMINAL_DOWNLOAD TRUE USES_TERMINAL_UPDATE TRUE
    )
endfunction()

# ep_meson(<name> GIT <url> TAG <ref> [OPTIONS <meson opts...>])
# meson-based dependency (fontconfig et al) driven through EpMeson.cmake with
# the clang-cl native file; the whole meson pipeline runs in the configure
# step, build/install steps are no-ops.
function(ep_meson name)
    cmake_parse_arguments(E "" "TAG" "GIT;OPTIONS" ${ARGN})
    set(_opts_file "${CMAKE_BINARY_DIR}/ep/${name}-mesonopts.cmake")
    string(REPLACE ";" "
" _opt_lines "${E_OPTIONS}")
    file(WRITE "${_opts_file}" "${_opt_lines}")
    ExternalProject_Add(${name}
        GIT_REPOSITORY "${E_GIT}"
        GIT_TAG "${E_TAG}"
        GIT_SHALLOW TRUE
        GIT_PROGRESS TRUE
        PREFIX "${CMAKE_BINARY_DIR}/ep/${name}"
        INSTALL_DIR "${XER_PREFIX}"
        CONFIGURE_COMMAND "${CMAKE_COMMAND}"
            "-DLLVM_BIN=${XER_TOOLCHAINS}/llvm-project/bin"
            "-DNINJA_DIR=${XER_TOOLCHAINS}/ninja"
            "-DNASM_DIR=${XER_TOOLCHAINS}/nasm"
            "-DPYTHON_DIR=C:/Users/alino/AppData/Local/Programs/Python/Python313"
            "-DXWIN_ROOT=${XER_TOOLCHAINS}/xwin"
            "-DINSTALL_PREFIX=${XER_PREFIX}"
            "-DSOURCE_DIR=<SOURCE_DIR>"
            "-DBINARY_DIR=<BINARY_DIR>"
            "-DMESON_OPTIONS_FILE=${_opts_file}"
            -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpMeson.cmake"
        BUILD_COMMAND "${CMAKE_COMMAND}" -E echo "${name} built in configure step"
        INSTALL_COMMAND "${CMAKE_COMMAND}" -E echo "${name} installed in configure step"
        LOG_CONFIGURE TRUE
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
            LIBXML2_WITH_PYTHON=OFF LIBXML2_WITH_LZMA=ON "CMAKE_PREFIX_PATH=${XER_PREFIX}" LIBXML2_WITH_ZLIB=ON LIBXML2_WITH_ICONV=OFF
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
            FT_DISABLE_HARFBUZZ=TRUE FT_REQUIRE_BROTLI=ON "BROTLI_ROOT=${XER_PREFIX}"
            "ZLIB_ROOT=${XER_PREFIX}" "PNG_ROOT=${XER_PREFIX}"
)
ExternalProject_Add_StepDependencies(freetype configure zlib libpng brotli)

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

# --- wave 5: skia dependency set ------------------------------------------

# bzip2 — hand-written cmake overlay (upstream ships no cmake)
ep_cmake(bzip2
    GIT https://github.com/libarchive/bzip2.git
    TAG bzip2-1.0.8
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" -E copy
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/bzip2/CMakeLists.txt"
            "<SOURCE_DIR>/"
)

# harfbuzz — text shaping for skia (cmake build upstream)
ep_cmake(harfbuzz
    GIT https://github.com/harfbuzz/harfbuzz.git
    TAG 10.1.0
    DEFINES HB_BUILD_TESTS=OFF HB_BUILD_UTILS=OFF HB_BUILD_SUBSET=ON
            HB_HAVE_FREETYPE=ON HB_HAVE_GLIB=OFF HB_BUILD_SHARED_LIBS=OFF
            "CMAKE_PREFIX_PATH=${XER_PREFIX}"
)
ExternalProject_Add_StepDependencies(harfbuzz configure freetype zlib libpng bzip2)

# vulkan-headers + utility libraries — skia vulkan backend
ep_cmake(vulkan-headers
    GIT https://github.com/KhronosGroup/Vulkan-Headers.git
    TAG v1.4.303
)

ep_cmake(vulkan-utility-libraries
    GIT https://github.com/KhronosGroup/Vulkan-Utility-Libraries.git
    TAG v1.4.303
    DEFINES VUL_MOCK_ANDROID=OFF BUILD_TESTS=OFF
)
ExternalProject_Add_StepDependencies(vulkan-utility-libraries configure vulkan-headers)

# dlfcn-win32 — dlopen shim for windows plugins
ep_cmake(dlfcn-win32
    GIT https://github.com/dlfcn-win32/dlfcn-win32.git
    TAG v1.4.1
    DEFINES BUILD_TESTING=OFF CMAKE_POLICY_VERSION_MINIMUM=3.5
)

# libaom — avif/heif codec backend (cmake-native, heavy)
ep_cmake(libaom
    GIT https://aomedia.googlesource.com/aom
    TAG v3.12.0
    DEFINES ENABLE_TESTS=0 ENABLE_DOCS=0 ENABLE_EXAMPLES=0 ENABLE_TOOLS=0
            CONFIG_AV1_ENCODER=1 CONFIG_AV1_DECODER=1 ENABLE_NASM=1
            "CMAKE_ASM_NASM_COMPILER=${XER_TOOLCHAINS}/nasm/nasm.exe"
)

# libavif — avif image codec for skia
ep_cmake(libavif
    GIT https://github.com/AOMediaCodec/libavif.git
    TAG v1.2.0
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" -E copy
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/libavif/merge_static_libs.cmake"
            "<SOURCE_DIR>/cmake/Modules/"
    DEFINES AVIF_CODEC_AOM=ON AVIF_LIBYUV=OFF AVIF_CODEC_DAV1D=OFF AVIF_BUILD_TESTS=OFF
            AVIF_BUILD_APPS=OFF AVIF_BUILD_SHARED_LIBS=OFF
            "CMAKE_PREFIX_PATH=${XER_PREFIX}"
)
ExternalProject_Add_StepDependencies(libavif configure libaom)

# dirent / egl-registry — header-only, staged by copy into the prefix
add_custom_target(dirent-headers ALL
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${XER_PREFIX}/include"
)
# (dirent/egl-registry copies land with their clone entries below)
ep_cmake(dirent
    GIT https://github.com/tronkko/dirent.git
    TAG 1.23.2
    DEFINES DIRENT_BUILD_TESTS=OFF CMAKE_POLICY_VERSION_MINIMUM=3.5
)

# egl-registry — pure header registry, no build system upstream:
# download the snapshot tarball and copy the egl+khr headers into the prefix.
add_custom_target(egl-registry ALL
    COMMAND "${CMAKE_COMMAND}"
        -DURL=https://github.com/KhronosGroup/EGL-Registry/archive/refs/heads/main.tar.gz
        -DKIND=egl
        -DPREFIX="${XER_PREFIX}"
        -DWORK="${CMAKE_BINARY_DIR}/eglreg"
        -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/FetchHeaders.cmake"
    COMMENT "Staging EGL-Registry headers"
)

# directx-dxc — DXC shader compiler: prebuilt release binaries (building
# dxc from source is an llvm-sized build with no benefit for skia use)
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/dxc")
add_custom_target(directx-dxc ALL
    COMMAND "${CMAKE_COMMAND}"
        -DURL=https://github.com/microsoft/DirectXShaderCompiler/releases/download/v1.8.2407/dxc_2024_07_31.zip
        -DDEST="${CMAKE_BINARY_DIR}/dxc"
        -DPREFIX="${XER_PREFIX}"
        -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/FetchDXC.cmake"
    COMMENT "Fetching prebuilt DirectXShaderCompiler binaries"
)

# jxrlib — JPEG-XR codec: hand-written cmake overlay (upstream is makefile-only)
ep_cmake(jxrlib
    GIT https://github.com/4creators/jxrlib.git
    TAG master
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" -E copy
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/jxrlib/CMakeLists.txt"
            "<SOURCE_DIR>/"
)

# gperf — perfect-hash generator tool for fontconfig/skia-adjacent codegen
# gperf: savannah git misses the gnulib submodule — the release tarball is
# self-contained. Fetch, overlay the hand-written cmake, build+install.
add_custom_target(gperf ALL
    COMMAND "${CMAKE_COMMAND}"
        -DURL=https://ftp.gnu.org/pub/gnu/gperf/gperf-3.1.tar.gz
        -DOVERLAY="${CMAKE_SOURCE_DIR}/../../cmake/deps/gperf/CMakeLists.txt"
        -DPREFIX="${XER_PREFIX}"
        -DWORK="${CMAKE_BINARY_DIR}/gperfwork"
        -DTOOLCHAIN_FILE="${XER_TOOLCHAIN_FILE}"
        -DNINJA_EXE="${_ninja_exe}"
        -DLLVM_BIN="${XER_TOOLCHAINS}/llvm-project/bin"
        -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/FetchGperf.cmake"
    COMMENT "Building gperf from release tarball"
)

# --- wave 6: remaining imaging/document libraries -------------------------

# jbig2dec — jbig2 decoder (cmake upstream since 0.17)
ep_cmake(jbig2dec
    GIT https://github.com/ArtifexSoftware/jbig2dec.git
    TAG 0.20
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" -E copy
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/jbig2dec/CMakeLists.txt"
            "<SOURCE_DIR>/"
)

# libraw — raw camera image decoder (ships cmake upstream)
ep_cmake(libraw
    GIT https://github.com/LibRaw/LibRaw.git
    TAG 0.21.3
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" -E copy
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/libraw/CMakeLists.txt"
            "<SOURCE_DIR>/"
)
ExternalProject_Add_StepDependencies(libraw configure zlib libjpeg-turbo libwebp zstd xz)

# fontconfig — font discovery for skia (meson-only upstream)
ep_meson(fontconfig
    GIT https://gitlab.freedesktop.org/fontconfig/fontconfig.git
    TAG 2.15.0
    OPTIONS -Dtests=disabled -Ddoc=disabled -Dtools=disabled
)
ExternalProject_Add_StepDependencies(fontconfig configure freetype expat gperf)

# ---------------------------------------------------------------------------
# gn/automake libraries — wired through the toolchain helper modules.
# These entries are the heavyweights (v8/skia/ffmpeg/icu) and consume the
# system base libraries above instead of their bundled copies.
# ---------------------------------------------------------------------------
# (entries land here as they are validated — see ToolchainGN.cmake /
#  ToolchainAutomake.cmake; base libs are already consumable through
#  ${XER_PREFIX})
