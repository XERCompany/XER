cmake_minimum_required(VERSION 3.20)
# Hand-written cmake build for jbig2dec (static) — upstream ships autotools
# only. Uses the upstream config_win32.h as the windows config header.
project(jbig2dec C)

set(SRC ${CMAKE_CURRENT_SOURCE_DIR})
# config_win32.h is upstream's msvc config — expose it as config.h
file(COPY ${SRC}/config_win32.h DESTINATION ${CMAKE_CURRENT_BINARY_DIR})
file(RENAME ${CMAKE_CURRENT_BINARY_DIR}/config_win32.h ${CMAKE_CURRENT_BINARY_DIR}/config.h)

add_library(jbig2dec STATIC
    ${SRC}/jbig2.c ${SRC}/jbig2_arith.c ${SRC}/jbig2_arith_iaid.c
    ${SRC}/jbig2_arith_int.c ${SRC}/jbig2_generic.c ${SRC}/jbig2_halftone.c
    ${SRC}/jbig2_huffman.c ${SRC}/jbig2_hufftab.c ${SRC}/jbig2_image.c
    ${SRC}/jbig2_image_pbm.c ${SRC}/jbig2_mmr.c ${SRC}/jbig2_page.c
    ${SRC}/jbig2_refinement.c ${SRC}/jbig2_segment.c ${SRC}/jbig2_symbol_dict.c
    ${SRC}/jbig2_text.c)
target_include_directories(jbig2dec PUBLIC ${SRC} PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_compile_definitions(jbig2dec PRIVATE _CRT_SECURE_NO_WARNINGS)

install(TARGETS jbig2dec ARCHIVE DESTINATION lib)
install(FILES ${SRC}/jbig2.h DESTINATION include)
