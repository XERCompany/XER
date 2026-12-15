cmake_minimum_required(VERSION 3.20)
# Hand-written cmake build for bzip2 (static) — upstream ships no cmake.
project(bzip2 C)

set(SRC ${CMAKE_CURRENT_SOURCE_DIR})
add_library(bz2 STATIC
    ${SRC}/blocksort.c ${SRC}/huffman.c ${SRC}/crctable.c
    ${SRC}/randtable.c ${SRC}/compress.c ${SRC}/decompress.c ${SRC}/bzlib.c)
target_include_directories(bz2 PUBLIC ${SRC})
target_compile_definitions(bz2 PRIVATE _CRT_SECURE_NO_WARNINGS WIN32)
set_target_properties(bz2 PROPERTIES OUTPUT_NAME bz2)

install(TARGETS bz2 ARCHIVE DESTINATION lib)
install(FILES ${SRC}/bzlib.h DESTINATION include)
