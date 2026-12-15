cmake_minimum_required(VERSION 3.20)
# Hand-written cmake build for libmp3lame (static) — replaces the
# autoconf/libtool build entirely: no posix shell required anywhere.
project(mp3lame C)

set(SRC ${CMAKE_CURRENT_SOURCE_DIR}/libmp3lame)
add_library(mp3lame STATIC
    ${SRC}/VbrTag.c ${SRC}/bitstream.c ${SRC}/encoder.c ${SRC}/fft.c
    ${SRC}/gain_analysis.c ${SRC}/id3tag.c ${SRC}/lame.c
    ${SRC}/mpglib_interface.c ${SRC}/newmdct.c ${SRC}/presets.c
    ${SRC}/psymodel.c ${SRC}/quantize.c ${SRC}/quantize_pvt.c
    ${SRC}/reservoir.c ${SRC}/set_get.c ${SRC}/tables.c
    ${SRC}/takehiro.c ${SRC}/util.c ${SRC}/vbrquantize.c ${SRC}/version.c)

target_include_directories(mp3lame PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
                                   PRIVATE ${SRC} ${CMAKE_CURRENT_SOURCE_DIR})
# lame reaches for config.h only under HAVE_CONFIG_H; the defaults in
# the sources are correct for a modern Windows/MSVC-ABI target.
target_compile_definitions(mp3lame PRIVATE
    HAVE_STDINT_H=1 HAVE_ERRNO_H=1 HAVE_FCNTL_H=1 HAVE_LIMITS_H=1
    STDC_HEADERS=1 USE_LAYER_2=0
    HAVE_INTTYPES_H=1)
target_compile_definitions(mp3lame PRIVATE _CRT_SECURE_NO_WARNINGS WIN32 ieee754_float32_t=float)

install(TARGETS mp3lame ARCHIVE DESTINATION lib)
install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/include/lame.h
        DESTINATION include/lame)
