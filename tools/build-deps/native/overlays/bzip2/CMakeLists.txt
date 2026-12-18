cmake_minimum_required(VERSION 3.20)
project(bzip2 C)

add_library(bz2 STATIC
    blocksort.c huffman.c crctable.c randtable.c compress.c decompress.c bzlib.c)
target_include_directories(bz2 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
set_target_properties(bz2 PROPERTIES POSITION_INDEPENDENT_CODE ON)

install(TARGETS bz2 ARCHIVE DESTINATION lib)
install(FILES bzlib.h DESTINATION include)
