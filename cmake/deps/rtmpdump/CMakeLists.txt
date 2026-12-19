cmake_minimum_required(VERSION 3.20)
project(rtmpdump VERSION 2.6 LANGUAGES C)

# crypto is intentionally disabled (NO_CRYPTO): the RTMPE handshake needs
# OpenSSL, which windows-hosted XER does not carry into the posix shim; plain
# rtmp/rtmps through ffmpeg's own TLS stack remains available.
file(GLOB RTMP_SRCS "${CMAKE_CURRENT_SOURCE_DIR}/librtmp/*.c")
add_library(rtmp STATIC ${RTMP_SRCS})
target_include_directories(rtmp PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(rtmp PRIVATE NO_CRYPTO)
install(TARGETS rtmp ARCHIVE DESTINATION lib)
file(GLOB RTMP_HDRS "${CMAKE_CURRENT_SOURCE_DIR}/librtmp/*.h")
install(FILES ${RTMP_HDRS} DESTINATION include/librtmp)

file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/librtmp.pc.in"
"prefix=@CMAKE_INSTALL_PREFIX@
exec_prefix=\${prefix}
libdir=\${exec_prefix}/lib
includedir=\${prefix}/include

Name: librtmp
Description: RTMP client library
Version: @PROJECT_VERSION@
Requires:
Libs: -L\${libdir} -lrtmp
Libs.private: -lwinmm -lws2_32
Cflags: -I\${includedir}
")
configure_file("${CMAKE_CURRENT_BINARY_DIR}/librtmp.pc.in" "${CMAKE_CURRENT_BINARY_DIR}/librtmp.pc" @ONLY)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/librtmp.pc" DESTINATION lib/pkgconfig)
