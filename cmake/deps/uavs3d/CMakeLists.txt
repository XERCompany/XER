cmake_minimum_required(VERSION 3.20)
project(uavs3d C)

# Upstream v1.1 ships a linux-only cmake (gcc flags, version.sh through bash,
# pthread Threads) though the decoder itself carries win32thread.c — this
# overlay builds the library directly for the clang-cl toolchain.
if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/version.h")
    file(WRITE "${CMAKE_CURRENT_SOURCE_DIR}/version.h"
"#ifndef __VERSION_H__
#define __VERSION_H__
#define VER_MAJOR 1
#define VER_MINOR 1
#define VER_BUILD 45
#define VERSION_TYPE \"release\"
#define VERSION_STR \"1.1.45\"
#define VERSION_SHA1 \"v1.1\"
#endif
")
endif()

file(GLOB UAVS3D_CORE "${CMAKE_CURRENT_SOURCE_DIR}/source/decore/*.c")
file(GLOB UAVS3D_DEC  "${CMAKE_CURRENT_SOURCE_DIR}/source/decoder/*.c")
file(GLOB UAVS3D_SSE  "${CMAKE_CURRENT_SOURCE_DIR}/source/decore/sse/*.c")
file(GLOB UAVS3D_AVX2 "${CMAKE_CURRENT_SOURCE_DIR}/source/decore/avx2/*.c")

add_library(uavs3d STATIC ${UAVS3D_CORE} ${UAVS3D_DEC} ${UAVS3D_SSE} ${UAVS3D_AVX2})
target_include_directories(uavs3d PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/source/decore"
    "${CMAKE_CURRENT_SOURCE_DIR}/source/decoder")

# clang enforces intrinsics target features even in clang-cl mode: the sse
# units use up to SSE4.1, the avx2 units AVX2.
if(UAVS3D_SSE)
    set_source_files_properties(${UAVS3D_SSE} PROPERTIES COMPILE_OPTIONS "-msse4.2")
endif()
if(UAVS3D_AVX2)
    set_source_files_properties(${UAVS3D_AVX2} PROPERTIES COMPILE_OPTIONS "-mavx2")
endif()

install(TARGETS uavs3d ARCHIVE DESTINATION lib LIBRARY DESTINATION lib)

# This port is static-only: consumers must never see __declspec(dllimport).
# Install a copy of the public header with the import/export decoration
# compiled out.
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/source/decoder/uavs3d.h" _uavs3d_h)
string(REPLACE "__declspec(dllimport)" "" _uavs3d_h "${_uavs3d_h}")
string(REPLACE "__declspec(dllexport)" "" _uavs3d_h "${_uavs3d_h}")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/uavs3d.h" "${_uavs3d_h}")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/uavs3d.h" DESTINATION include)
