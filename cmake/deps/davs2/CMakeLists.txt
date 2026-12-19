cmake_minimum_required(VERSION 3.20)
project(davs2 VERSION 1.7.0 LANGUAGES C CXX ASM_NASM)

# davs2 upstream ships vs2013 projects and a linux makefile; this overlay
# builds the decoder library directly. configw.h is the upstream windows
# configuration header (win32 threads enabled).
if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/source/common/version.h")
    file(WRITE "${CMAKE_CURRENT_SOURCE_DIR}/source/common/version.h"
"#ifndef __DAVS2_VERSION_H__
#define __DAVS2_VERSION_H__
#define VER_MAJOR 1
#define VER_MINOR 7
#define VER_BUILD 0
#define VERSION_TYPE \"release\"
#define VERSION_STR \"1.7.0\"
#define VERSION_SHA1 \"davs2-1.7\"
#define XVERSION_STR VERSION_STR
#define XBUILD_TIME \"release\"
#endif
")
endif()

file(GLOB DAVS2_SRCS "${CMAKE_CURRENT_SOURCE_DIR}/source/common/*.cc")
# x86_64 uses the intrinsic vector units instead of the 32-bit-only nasm asm
# (upstream: "we do not have 64-bit asm"); avx2 units carry -mavx2.
file(GLOB DAVS2_VEC "${CMAKE_CURRENT_SOURCE_DIR}/source/common/vec/*.cc")
list(APPEND DAVS2_SRCS ${DAVS2_VEC})
# x86_64 still links the nasm units (x264-style x86inc framework) — the
# "no 64-bit asm" comment in the linux makefile is stale, ASMSRC is active.
set(DAVS2_ASM
    source/common/x86/const-a.asm
    source/common/x86/blockcopy8.asm
    source/common/x86/cpu-a.asm
    source/common/x86/dct8.asm
    source/common/x86/mc-a2.asm
    source/common/x86/pixeladd8.asm
    source/common/x86/quant8.asm)
set(CMAKE_ASM_NASM_FLAGS "${CMAKE_ASM_NASM_FLAGS} -DARCH_X86_64=1 -I${CMAKE_CURRENT_SOURCE_DIR}/source/common/x86/")
enable_language(ASM_NASM)
list(APPEND DAVS2_SRCS ${DAVS2_ASM})
# the avx2 units use msvc-only union member access on vector types that
# clang/gcc reject; the sse units cover the same entry points.
# list(FILTER DAVS2_SRCS EXCLUDE REGEX "intrinsic_.*avx")
add_library(davs2 STATIC ${DAVS2_SRCS})
target_include_directories(davs2 PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/source"
    PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/source/common")
# HIGH_BIT_DEPTH/BIT_DEPTH come from the build system upstream (vs2013 sets
# HIGH_BIT_DEPTH=0 for the 8-bit configuration); version.h is generated there.
target_compile_definitions(davs2 PRIVATE _CRT_SECURE_NO_WARNINGS HAVE_CONFIG_H=1
    HIGH_BIT_DEPTH=0 BIT_DEPTH=8 ARCH_X86_64=1 DAVS2_EXPORTS)
target_compile_features(davs2 PRIVATE cxx_std_11)
foreach(src IN LISTS DAVS2_VEC)
    get_filename_component(fname "${src}" NAME)
    if(fname MATCHES "avx2|_avx")
        set_source_files_properties("${src}" PROPERTIES COMPILE_OPTIONS "-mavx2")
    else()
        set_source_files_properties("${src}" PROPERTIES COMPILE_OPTIONS "-msse4.2")
    endif()
endforeach()

install(TARGETS davs2 ARCHIVE DESTINATION lib)
install(FILES source/davs2.h DESTINATION include)

file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/davs2.pc.in"
"prefix=@CMAKE_INSTALL_PREFIX@
exec_prefix=\${prefix}
libdir=\${exec_prefix}/lib
includedir=\${prefix}/include

Name: davs2
Description: AVS2 video decoder
Version: @PROJECT_VERSION@
Libs: -L\${libdir} -ldavs2
Cflags: -I\${includedir} -DDAVS2_STATIC
")
configure_file("${CMAKE_CURRENT_BINARY_DIR}/davs2.pc.in" "${CMAKE_CURRENT_BINARY_DIR}/davs2.pc" @ONLY)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/davs2.pc" DESTINATION lib/pkgconfig)
