cmake_minimum_required(VERSION 3.20)
project(celt VERSION 0.11.4 LANGUAGES C)

file(GLOB CELT_SRCS "${CMAKE_CURRENT_SOURCE_DIR}/libcelt/*.c")
list(FILTER CELT_SRCS EXCLUDE REGEX "testcelt|dump_modes|c64_fft")
# the float build uses the floating-point static modes; the fixed-point
# variant is mutually exclusive upstream.
# static_modes sources are #included by modes.c, never compiled standalone.
list(FILTER CELT_SRCS EXCLUDE REGEX "static_modes")
add_library(celt0 STATIC ${CELT_SRCS})
target_include_directories(celt0 PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/libcelt")
target_compile_definitions(celt0 PRIVATE _CRT_SECURE_NO_WARNINGS)
install(TARGETS celt0 ARCHIVE DESTINATION lib)
install(FILES libcelt/celt.h libcelt/celt_types.h libcelt/celt_header.h
        DESTINATION include/celt)

file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/celt.pc.in"
"prefix=@CMAKE_INSTALL_PREFIX@
exec_prefix=\${prefix}
libdir=\${exec_prefix}/lib
includedir=\${prefix}/include

Name: celt
Description: CELT ultra-low delay audio codec
Version: @PROJECT_VERSION@
Libs: -L\${libdir} -lcelt0
Libs.private: -lm
Cflags: -I\${includedir}
")
configure_file("${CMAKE_CURRENT_BINARY_DIR}/celt.pc.in" "${CMAKE_CURRENT_BINARY_DIR}/celt.pc" @ONLY)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/celt.pc" DESTINATION lib/pkgconfig)
