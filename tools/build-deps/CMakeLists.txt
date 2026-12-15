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
    cmake_parse_arguments(E "" "TAG;SOURCE_SUBDIR" "GIT;DEFINES;PATCH" ${ARGN})
    set(_subdir_args "")
    if(E_SOURCE_SUBDIR)
        set(_subdir_args SOURCE_SUBDIR "${E_SOURCE_SUBDIR}")
    endif()
    set(_defines "")
    foreach(d IN LISTS E_DEFINES)
        list(APPEND _defines "-D${d}")
    endforeach()
    ExternalProject_Add(${name}
        GIT_REPOSITORY "${E_GIT}"
        GIT_TAG "${E_TAG}"
        GIT_SHALLOW TRUE
        GIT_PROGRESS TRUE
        ${_subdir_args}
        PREFIX "${CMAKE_BINARY_DIR}/ep/${name}"
        INSTALL_DIR "${XER_PREFIX}"
        CMAKE_GENERATOR Ninja
        CMAKE_GENERATOR_PLATFORM ""
        CMAKE_ARGS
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
    DEFINES tiff-tests=OFF tiff-tools=OFF BUILD_SHARED_LIBS=OFF CMAKE_POLICY_VERSION_MINIMUM=3.5
            "ZLIB_ROOT=${XER_PREFIX}"
)
ExternalProject_Add_StepDependencies(libtiff configure zlib libjpeg-turbo zstd xz)

ep_cmake(openexr
    GIT https://github.com/AcademySoftwareFoundation/openexr.git
    TAG v3.3.3
    DEFINES BUILD_TESTING=OFF OPENEXR_BUILD_TOOLS=OFF OPENEXR_BUILD_EXAMPLES=OFF
            BUILD_SHARED_LIBS=OFF OPENEXR_BUILD_PYTHON=OFF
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


# ---------------------------------------------------------------------------
# gn/automake libraries — wired through the toolchain helper modules.
# These entries are the heavyweights (v8/skia/ffmpeg/icu) and consume the
# system base libraries above instead of their bundled copies.
# ---------------------------------------------------------------------------
# (entries land here as they are validated — see ToolchainGN.cmake /
#  ToolchainAutomake.cmake; base libs are already consumable through
#  ${XER_PREFIX})
