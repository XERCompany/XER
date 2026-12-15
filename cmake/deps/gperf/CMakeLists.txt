cmake_minimum_required(VERSION 3.20)
# Hand-written cmake build for gperf — upstream is autotools-only. gperf is
# a build *tool* (perfect hash generator), installed into the prefix bin.
project(gperf CXX)

set(SRC ${CMAKE_CURRENT_SOURCE_DIR})
# minimal autotools config.h replacement
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/config.h
"#define PACKAGE_NAME \"gperf\"\n#define PACKAGE_VERSION \"3.1\"\n#define VERSION \"3.1\"\n")
file(GLOB lib_srcs ${SRC}/lib/*.cc)
file(GLOB src_srcs ${SRC}/src/*.cc)
add_executable(gperf ${lib_srcs} ${src_srcs})
target_include_directories(gperf PRIVATE ${SRC}/lib ${SRC}/src ${CMAKE_CURRENT_BINARY_DIR})
target_compile_definitions(gperf PRIVATE _CRT_SECURE_NO_WARNINGS HAVE_CONFIG_H)
set_target_properties(gperf PROPERTIES CXX_STANDARD 17)

install(TARGETS gperf RUNTIME DESTINATION bin)
