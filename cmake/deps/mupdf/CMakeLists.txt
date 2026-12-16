cmake_minimum_required(VERSION 3.20)
# Hand-written build for mupdf (overlay) — mirrors the proven direct-compile
# driver: core modules + bundled thirdparty into one static mupdf.lib.
project(mupdf C CXX)

set(MP ${CMAKE_CURRENT_SOURCE_DIR})
set(TPD ${MP}/thirdparty)

set(INCS
    ${MP}/include ${MP}/generated ${MP}/source/fitz ${MP}/source/pdf
    ${TPD}/freetype/include ${TPD}/harfbuzz/src ${TPD}/jbig2dec
    ${TPD}/openjpeg/src/lib/openjp2 ${TPD}/mujs ${TPD}/lcms2/include
    ${TPD}/gumbo-parser/src ${TPD}/gumbo-parser/visualc/include
    ${TPD}/zlib ${TPD}/libjpeg ${TPD}/brotli/c/include
    ${TPD}/cmark-gfm/src ${TPD}/cmark-gfm/extensions)

add_compile_definitions(
    WIN32 _CRT_SECURE_NO_WARNINGS _CRT_NON_CONFORMING_SWPRINTFS
    HAVE_STDINT_H OPJ_STATIC FT2_BUILD_LIBRARY FZ_ENABLE_JS=0)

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
mp_exclude(FITZ_SRC output-docx.c output-pdfocr.c)
mp_set(PDF_SRC ${MP}/source/pdf/*.c)
mp_set(XPS_SRC ${MP}/source/xps/*.c)
mp_set(SVG_SRC ${MP}/source/svg/*.c)
mp_set(CBZ_SRC ${MP}/source/cbz/*.c)
mp_set(HTML_SRC ${MP}/source/html/*.c)

# freetype — curated base + module list (driver-proven set)
set(FREETYPE_SRC "")
foreach(d base autofit bdf cache cff cid gzip lzw bzip2 pcf pfr psaux
          pshinter psnames raster sfnt smooth truetype type1 type42 winfonts)
    file(GLOB _f ${TPD}/freetype/src/${d}/*.c)
    list(APPEND FREETYPE_SRC ${_f})
endforeach()

mp_set(HARFBUZZ_SRC ${TPD}/harfbuzz/src/*.cc)
mp_exclude(HARFBUZZ_SRC hb-coretext.cc hb-directwrite.cc hb-uniscribe.cc
    hb-gdi.cc hb-glib.cc hb-gobject.cc hb-graphite2.cc hb-icu.cc
    main.cc test.cc)
foreach(s IN LISTS HARFBUZZ_SRC)
    get_filename_component(_n "${s}" NAME)
    if(_n MATCHES "^(test-|dump-)")
        list(REMOVE_ITEM HARFBUZZ_SRC "${s}")
    endif()
endforeach()

mp_set(JBIG2_SRC ${TPD}/jbig2dec/*.c)
mp_exclude(JBIG2_SRC jbig2_image_png.c jbig2dec.c getopt.c getopt1.c sha1.c
    test_jbig2dec.py pbm2png.c)

mp_set(OPENJPEG_SRC ${TPD}/openjpeg/src/lib/openjp2/*.c)
mp_exclude(OPENJPEG_SRC bench_dwt.c test_sparse_array.c t1_generate_luts.c
    opj_mkelement.c cidx_manager.c phix_manager.c ppix_manager.c
    thix_manager.c tpix_manager.c)

mp_set(LCMS_SRC ${TPD}/lcms2/src/*.c)
mp_set(GUMBO_SRC ${TPD}/gumbo-parser/src/*.c)
mp_set(ZLIB_SRC ${TPD}/zlib/*.c)
mp_set(LIBJPEG_SRC ${TPD}/libjpeg/*.c)
mp_exclude(LIBJPEG_SRC cjpeg.c djpeg.c jpegtran.c rdjpgcom.c wrjpgcom.c
    cdjpeg.c rdcolmap.c rdbmp.c rdgif.c rdppm.c rdrle.c rdswitch.c
    rdtarga.c wrbmp.c wrgif.c wrppm.c wrrle.c wrtarga.c ckconfig.c
    example.c jmemdos.c ansi2knr.c jmemmac.c jmemname.c)
mp_set(MUJS_SRC ${TPD}/mujs/*.c)
mp_set(CMARK_SRC ${TPD}/cmark-gfm/src/*.c ${TPD}/cmark-gfm/extensions/*.c)

add_library(mupdf STATIC
    ${FITZ_SRC} ${PDF_SRC} ${XPS_SRC} ${SVG_SRC} ${CBZ_SRC} ${HTML_SRC}
    ${FREETYPE_SRC} ${HARFBUZZ_SRC} ${JBIG2_SRC} ${OPENJPEG_SRC}
    ${LCMS_SRC} ${GUMBO_SRC} ${ZLIB_SRC} ${LIBJPEG_SRC} ${MUJS_SRC}
    ${CMARK_SRC})
target_include_directories(mupdf PRIVATE ${INCS})
target_include_directories(mupdf SYSTEM PUBLIC
    $<BUILD_INTERFACE:${MP}/include>
    $<INSTALL_INTERFACE:include>)
set_target_properties(mupdf PROPERTIES OUTPUT_NAME mupdf)

install(TARGETS mupdf ARCHIVE DESTINATION lib)
install(DIRECTORY include/mupdf DESTINATION include)
