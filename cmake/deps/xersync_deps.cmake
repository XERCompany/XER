# XERSyncDev dependency provider.
#
# All project libraries are expected in the shared prefix produced by:
#   xer_sync_dev sync third_party/3RD.xersyunc
#   xer_sync_dev cmake-gen third_party/3RD.xersyunc
#   xer_sync_dev --cmake-build-all third_party/3RD.xersyunc
#
# This file deliberately does not fall back to vcpkg, apt, pacman, MSYS2 or
# ad-hoc system include directories. Toolchain/tooling packages used only to
# bootstrap xer_sync_dev are outside the project dependency graph.

get_filename_component(_xer_repo_root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(XER_XERSYNC_PREFIX "${_xer_repo_root}/third_party/.xersync-build/prefix"
    CACHE PATH "XERSyncDev dependency prefix")

if(NOT IS_DIRECTORY "${XER_XERSYNC_PREFIX}")
    message(WARNING
        "XERSyncDev dependency prefix does not exist: ${XER_XERSYNC_PREFIX}\n"
        "Populate it before configuring, for example:\n"
        "  xer_sync_dev sync third_party/3RD.xersyunc\n"
        "  xer_sync_dev cmake-gen third_party/3RD.xersyunc\n"
        "  xer_sync_dev --cmake-build-all third_party/3RD.xersyunc")
endif()

list(PREPEND CMAKE_PREFIX_PATH "${XER_XERSYNC_PREFIX}")

# Static archives in the prefix carry no transitive dependency metadata, so
# compat targets and hand-written module CMakeLists reference sibling
# libraries by bare name (-lz, -lbz2, -llzma, -liconv, ...). Make the prefix
# lib dir a global link search path once, here, instead of repeating it in
# every consumer.
if(IS_DIRECTORY "${XER_XERSYNC_PREFIX}/lib")
    link_directories("${XER_XERSYNC_PREFIX}/lib")
endif()

# Same rationale for headers: several modules include dep headers bare
# (json/json.h, include/core/SkCanvas.h) without linking the matching
# imported target. The prefix include dir is the system include root.
if(IS_DIRECTORY "${XER_XERSYNC_PREFIX}/include")
    include_directories("${XER_XERSYNC_PREFIX}/include")
endif()
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

# pkg-config remains only a consumer of artifacts inside the XERSyncDev prefix
# (notably FFmpeg .pc files). It never points at a distribution pkgconfig dir.
set(ENV{PKG_CONFIG_LIBDIR} "${XER_XERSYNC_PREFIX}/lib/pkgconfig")
set(ENV{PKG_CONFIG_PATH} "")

# pkg-config itself comes from the manifest's pkg-config-lite binary dep —
# llvm-mingw ships none and no host installation may leak in.
if(NOT PKG_CONFIG_EXECUTABLE)
    file(GLOB _xer_pc_candidates
         "${_xer_repo_root}/third_party/pkg-config-lite/*/bin/pkg-config.exe"
         "${_xer_repo_root}/third_party/pkg-config-lite/bin/pkg-config.exe")
    if(_xer_pc_candidates)
        list(GET _xer_pc_candidates 0 _xer_pc_exe)
        set(PKG_CONFIG_EXECUTABLE "${_xer_pc_exe}" CACHE FILEPATH
            "pkg-config executable (xer_sync_dev pkg-config-lite)" FORCE)
    endif()
endif()

include("${CMAKE_CURRENT_LIST_DIR}/xersync_compat.cmake")
message(STATUS "XER deps: XERSyncDev prefix ${XER_XERSYNC_PREFIX}")
