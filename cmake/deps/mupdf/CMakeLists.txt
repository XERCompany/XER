cmake_minimum_required(VERSION 3.20)
# Hand-written build for mupdf (overlay) — mirrors the proven direct-compile
# driver: core modules + bundled thirdparty into one static mupdf.lib.
project(mupdf C CXX)

set(MP ${CMAKE_CURRENT_SOURCE_DIR})
set(TPD ${MP}/thirdparty)

# thirdparty comes from the shared deps prefix wherever it exists
# (freetype/jbig2dec/openjp2/jpeg/zlib); only lcms2 is compiled bundled —
# the prefix doesn't ship it.
find_library(FREETYPE_LIB NAMES freetype REQUIRED)
find_library(JBIG2_LIB NAMES jbig2dec REQUIRED)
find_library(OPENJP2_LIB NAMES openjp2 REQUIRED)
find_library(JPEG_LIB NAMES jpeg-static libjpeg REQUIRED)
find_library(ZLIB_LIB NAMES zlibstatic zlib REQUIRED)
find_path(PREFIX_INC NAMES freetype2/ft2build.h REQUIRED)

set(INCS
    ${MP}/include ${MP}/generated ${MP}/source/fitz ${MP}/source/pdf
    ${TPD}/mujs ${TPD}/lcms2/include
    ${PREFIX_INC} ${PREFIX_INC}/freetype2
    ${PREFIX_INC}/openjpeg-2.5)

add_compile_definitions(
    WIN32 _CRT_SECURE_NO_WARNINGS _CRT_NON_CONFORMING_SWPRINTFS
    HAVE_STDINT_H OPJ_STATIC FZ_ENABLE_JS=0 SHARE_JPEG
    HAVE_LCMS2MT TOFU TOFU_CJK MEMENTO_MUPDF_HACKS FZ_ENABLE_DOCX_OUTPUT=0
    FZ_ENABLE_HTML_ENGINE=0 FZ_ENABLE_HTML=0 FZ_ENABLE_EPUB=0
    FZ_ENABLE_MOBI=0 FZ_ENABLE_FB2=0 FZ_ENABLE_TXT=0 FZ_ENABLE_OFFICE=0)

# fitz/time.c exports its own gettimeofday, and so does librist (pulled in
# by ffmpeg) — keep mupdf's copy private or both can't link into one exe.
if(WIN32)
    add_compile_definitions(gettimeofday=fz_gettimeofday)
endif()

# deskew_sse.h uses SSE4.1 intrinsics (_mm_cvtepu8_epi32/_mm_mullo_epi32);
# x64 baseline is SSE2 so the target feature must be enabled explicitly.
if(WIN32)
    add_compile_options(-msse4.1)
endif()

function(mp_set out)
    set(_srcs "")
    foreach(pat IN LISTS ARGN)
        file(GLOB _p ${pat})
        list(APPEND _srcs ${_p})
    endforeach()
    set(${out} ${_srcs} PARENT_SCOPE)
endfunction()

function(mp_exclude var)
    set(_out "")
    foreach(s IN LISTS ${var})
        get_filename_component(_n "${s}" NAME)
        if(NOT _n IN_LIST ARGN)
            list(APPEND _out "${s}")
        endif()
    endforeach()
    set(${var} ${_out} PARENT_SCOPE)
endfunction()

mp_set(FITZ_SRC ${MP}/source/fitz/*.c)
# fitz/harfbuzz.c only feeds the fzhb_* shaping helpers consumed by the
# HTML/EPUB document family, which is disabled here (FZ_ENABLE_HTML=0);
# nothing else references fzhb_*, and the file needs hb.h that we do not
# wire in. Excluding it keeps the PDF/XPS/CBZ feature set intact.
list(REMOVE_ITEM FITZ_SRC ${MP}/source/fitz/harfbuzz.c)
mp_set(PDF_SRC ${MP}/source/pdf/*.c)
mp_set(XPS_SRC ${MP}/source/xps/*.c)
mp_set(SVG_SRC ${MP}/source/svg/*.c)
mp_set(CBZ_SRC ${MP}/source/cbz/*.c)

mp_set(LCMS_SRC ${TPD}/lcms2/src/*.c)
mp_set(CMARK_SRC ${TPD}/cmark-gfm/src/*.c ${TPD}/cmark-gfm/extensions/*.c)
mp_set(FONT_SRC ${MP}/generated/resources/fonts/urw/*.cff.c)
# Embedded font arrays are large string literals; optimization cannot improve
# them and only costs clang memory/time (upstream compiles generated/*.c -O0).
if(MSVC)
    set_source_files_properties(${FONT_SRC} PROPERTIES COMPILE_OPTIONS /Od)
else()
    set_source_files_properties(${FONT_SRC} PROPERTIES COMPILE_OPTIONS -O0)
endif()

# lcms2 ships as its own archive; mupdf pulls it transitively.
add_library(lcms2 STATIC ${LCMS_SRC})
# upstream lcms2 (the ffmpeg ep) is the canonical prefix provider; the bundled
# fork installs under its own historical name so it cannot shadow it.
set_target_properties(lcms2 PROPERTIES OUTPUT_NAME lcms2mt)
target_include_directories(lcms2 PUBLIC ${TPD}/lcms2/include)
target_include_directories(lcms2 PRIVATE ${TPD}/lcms2/src)

add_library(mupdf STATIC
    ${FITZ_SRC} ${PDF_SRC} ${XPS_SRC} ${SVG_SRC} ${CBZ_SRC}
    ${CMARK_SRC} ${FONT_SRC})
target_link_libraries(mupdf PUBLIC
    lcms2 ${FREETYPE_LIB} ${JBIG2_LIB}
    ${OPENJP2_LIB} ${JPEG_LIB} ${ZLIB_LIB})
target_include_directories(mupdf PRIVATE ${INCS})
target_include_directories(mupdf SYSTEM PUBLIC
    $<BUILD_INTERFACE:${MP}/include>
    $<INSTALL_INTERFACE:include>)
set_target_properties(mupdf PROPERTIES OUTPUT_NAME mupdf)

install(TARGETS mupdf lcms2 ARCHIVE DESTINATION lib)
install(FILES ${TPD}/lcms2/include/lcms2mt.h
        ${TPD}/lcms2/include/lcms2mt_plugin.h
        DESTINATION include)
install(DIRECTORY include/mupdf DESTINATION include)
