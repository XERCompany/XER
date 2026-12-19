cmake_minimum_required(VERSION 3.20)
project(vo-amrwbenc VERSION 0.1.3 LANGUAGES C)

file(GLOB AMRWB_SRCS "${CMAKE_CURRENT_SOURCE_DIR}/amrwbenc/src/*.c"
     "${CMAKE_CURRENT_SOURCE_DIR}/common/*.c")
add_library(vo-amrwbenc STATIC ${AMRWB_SRCS} wrapper.c)
target_include_directories(vo-amrwbenc PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}"
    PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/amrwbenc/inc"
    "${CMAKE_CURRENT_SOURCE_DIR}/common/include")
install(TARGETS vo-amrwbenc ARCHIVE DESTINATION lib)
install(FILES enc_if.h DESTINATION include/vo-amrwbenc)

file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/vo-amrwbenc.pc.in"
"prefix=@CMAKE_INSTALL_PREFIX@
exec_prefix=\${prefix}
libdir=\${exec_prefix}/lib
includedir=\${prefix}/include

Name: vo-amrwbenc
Description: VisualOn AMR-WB encoder
Version: @PROJECT_VERSION@
Libs: -L\${libdir} -lvo-amrwbenc
Libs.private: -lm
Cflags: -I\${includedir}
")
configure_file("${CMAKE_CURRENT_BINARY_DIR}/vo-amrwbenc.pc.in" "${CMAKE_CURRENT_BINARY_DIR}/vo-amrwbenc.pc" @ONLY)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/vo-amrwbenc.pc" DESTINATION lib/pkgconfig)
