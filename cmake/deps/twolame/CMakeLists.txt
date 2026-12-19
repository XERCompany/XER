cmake_minimum_required(VERSION 3.20)
project(twolame VERSION 0.4.0 LANGUAGES C)

file(GLOB TWOLAME_SRCS "${CMAKE_CURRENT_SOURCE_DIR}/libtwolame/*.c")
add_library(twolame STATIC ${TWOLAME_SRCS})
target_include_directories(twolame PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/libtwolame")
target_compile_definitions(twolame PRIVATE LIBTWOLAME_BUILD)
if(NOT CMAKE_C_COMPILER_ID MATCHES "MSVC" OR CMAKE_C_COMPILER_FRONTEND_VARIANT MATCHES "GNU")
endif()
install(TARGETS twolame ARCHIVE DESTINATION lib)
install(FILES libtwolame/twolame.h DESTINATION include)

file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/libtwolame.pc.in"
"prefix=@CMAKE_INSTALL_PREFIX@
exec_prefix=\${prefix}
libdir=\${exec_prefix}/lib
includedir=\${prefix}/include

Name: libtwolame
Description: MPEG Audio Layer II encoder
Version: @PROJECT_VERSION@
Libs: -L\${libdir} -ltwolame
Cflags: -I\${includedir} -DLIBTWOLAME_STATIC
")
configure_file("${CMAKE_CURRENT_BINARY_DIR}/libtwolame.pc.in" "${CMAKE_CURRENT_BINARY_DIR}/libtwolame.pc" @ONLY)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/libtwolame.pc" DESTINATION lib/pkgconfig)
