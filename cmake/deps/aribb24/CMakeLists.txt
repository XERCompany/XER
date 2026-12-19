cmake_minimum_required(VERSION 3.20)
project(aribb24 VERSION 1.0.3 LANGUAGES C)

file(GLOB ARIBB24_SRCS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.c")
add_library(aribb24 STATIC ${ARIBB24_SRCS})
target_include_directories(aribb24 PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src" "${CMAKE_INSTALL_PREFIX}/include")
target_compile_definitions(aribb24 PRIVATE _CRT_SECURE_NO_WARNINGS)
install(TARGETS aribb24 ARCHIVE DESTINATION lib)
file(GLOB ARIBB24_HDRS "${CMAKE_CURRENT_SOURCE_DIR}/src/aribb24/*.h")
install(FILES ${ARIBB24_HDRS} DESTINATION include/aribb24)

file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/aribb24.pc.in"
"prefix=@CMAKE_INSTALL_PREFIX@
exec_prefix=\${prefix}
libdir=\${exec_prefix}/lib
includedir=\${prefix}/include

Name: aribb24
Description: ARIB STD-B24 caption decoder
Version: @PROJECT_VERSION@
Libs: -L\${libdir} -laribb24
Cflags: -I\${includedir}
")
configure_file("${CMAKE_CURRENT_BINARY_DIR}/aribb24.pc.in" "${CMAKE_CURRENT_BINARY_DIR}/aribb24.pc" @ONLY)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/aribb24.pc" DESTINATION lib/pkgconfig)
