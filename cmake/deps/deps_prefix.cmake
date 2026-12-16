# XER dependency prefix provider.
#
# All project libraries are expected in the shared prefix produced by the
# tools/build-deps superbuild. This file deliberately does not fall back to
# vcpkg, apt, pacman, MSYS2 or ad-hoc system include directories.
# Toolchain/tooling packages used only to bootstrap the toolchain are outside
# the project dependency graph.

get_filename_component(_xer_repo_root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(XER_DEPS_PREFIX "${_xer_repo_root}/third_party/prefix"
    CACHE PATH "build-deps dependency prefix")
set(XER_TOOLCHAINS "${_xer_repo_root}/third_party/toolchains"
    CACHE PATH "Install.ps1-provisioned toolchain root (llvm-project, xwin, ...)")

if(NOT IS_DIRECTORY "${XER_DEPS_PREFIX}")
    message(WARNING
        "Dependency prefix does not exist: ${XER_DEPS_PREFIX}\n"
        "Populate it before configuring:
  powershell -File Install.ps1
  cmake -S tools/build-deps -B third_party/.build-deps -G Ninja
  cmake --build third_party/.build-deps")
endif()

list(PREPEND CMAKE_PREFIX_PATH "${XER_DEPS_PREFIX}")

# Static archives in the prefix carry no transitive dependency metadata, so
# compat targets and hand-written module CMakeLists reference sibling
# libraries by bare name (-lz, -lbz2, -llzma, -liconv, ...). Make the prefix
# lib dir a global link search path once, here, instead of repeating it in
# every consumer.
if(IS_DIRECTORY "${XER_DEPS_PREFIX}/lib")
    link_directories("${XER_DEPS_PREFIX}/lib")
endif()

# Same rationale for headers: several modules include dep headers bare
# (json/json.h, include/core/SkCanvas.h) without linking the matching
# imported target. The prefix include dir is the system include root.
if(IS_DIRECTORY "${XER_DEPS_PREFIX}/include")
    include_directories("${XER_DEPS_PREFIX}/include")
endif()
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

# pkg-config remains only a consumer of artifacts inside the deps prefix
# (notably FFmpeg .pc files). It never points at a distribution pkgconfig dir.
set(ENV{PKG_CONFIG_LIBDIR} "${XER_DEPS_PREFIX}/lib/pkgconfig")
set(ENV{PKG_CONFIG_PATH} "")

# pkg-config ships inside the bundled toolchain (third_party/toolchains/
# pkgconfig) or the legacy pkg-config-lite drop — no host installation may
# leak in.
if(NOT PKG_CONFIG_EXECUTABLE)
    file(GLOB _xer_pc_candidates
         "${_xer_repo_root}/third_party/toolchains/pkgconfig/pkg-config.exe"
         "${_xer_repo_root}/third_party/pkg-config-lite/*/bin/pkg-config.exe"
         "${_xer_repo_root}/third_party/pkg-config-lite/bin/pkg-config.exe")
    if(_xer_pc_candidates)
        list(GET _xer_pc_candidates 0 _xer_pc_exe)
        set(PKG_CONFIG_EXECUTABLE "${_xer_pc_exe}" CACHE FILEPATH
            "pkg-config executable" FORCE)
    endif()
endif()

include("${CMAKE_CURRENT_LIST_DIR}/deps_compat.cmake")
message(STATUS "XER deps: build-deps prefix ${XER_DEPS_PREFIX}")
