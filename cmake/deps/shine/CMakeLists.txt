cmake_minimum_required(VERSION 3.20)
project(shine VERSION 3.1.1 LANGUAGES C)

file(GLOB SHINE_SRCS "${CMAKE_CURRENT_SOURCE_DIR}/src/lib/*.c")
list(FILTER SHINE_SRCS EXCLUDE REGEX "kernels_arm|kernels_x86")
add_library(shine STATIC ${SHINE_SRCS})
target_include_directories(shine PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src/lib")
target_compile_definitions(shine PRIVATE SHINE_NO_BINS)
install(TARGETS shine ARCHIVE DESTINATION lib)
file(GLOB SHINE_HDRS "${CMAKE_CURRENT_SOURCE_DIR}/src/lib/*.h")
install(FILES ${SHINE_HDRS} DESTINATION include/shine)

file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/shine.pc.in"
"prefix=@CMAKE_INSTALL_PREFIX@
exec_prefix=\${prefix}
libdir=\${exec_prefix}/lib
includedir=\${prefix}/include

Name: shine
Description: Fixed-point MP3 encoder
Version: @PROJECT_VERSION@
Libs: -L\${libdir} -lshine
Libs.private: -lm
Cflags: -I\${includedir}
")
configure_file("${CMAKE_CURRENT_BINARY_DIR}/shine.pc.in" "${CMAKE_CURRENT_BINARY_DIR}/shine.pc" @ONLY)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/shine.pc" DESTINATION lib/pkgconfig)
