cmake_minimum_required(VERSION 3.20)
project(theora C)
# theora is autotools-only upstream; overlay mirrors the Makefile.am split:
# libtheoradec = decoder_sources, libtheoraenc = encoder_sources (shared
# core + encoder uniq). Arch asm is left out — the C fallbacks cover it.
set(_dec
    lib/apiwrapper.c lib/bitpack.c lib/decapiwrapper.c lib/decinfo.c
    lib/decode.c lib/dequant.c lib/fragment.c lib/huffdec.c lib/idct.c
    lib/info.c lib/internal.c lib/quant.c lib/state.c)
set(_enc_shared
    lib/apiwrapper.c lib/bitpack.c lib/dequant.c lib/fragment.c lib/idct.c
    lib/info.c lib/internal.c lib/state.c lib/quant.c)
set(_enc_uniq
    lib/analyze.c lib/fdct.c lib/encfrag.c lib/encapiwrapper.c lib/encinfo.c
    lib/encode.c lib/enquant.c lib/huffenc.c lib/mathops.c lib/mcenc.c
    lib/rate.c lib/tokenize.c)
find_library(OGG_LIBRARY NAMES ogg libogg REQUIRED)
find_path(OGG_INCLUDE_DIR ogg/ogg.h REQUIRED)
add_library(theoradec STATIC ${_dec})
target_include_directories(theoradec PRIVATE lib include "${OGG_INCLUDE_DIR}")
target_compile_definitions(theoradec PRIVATE OG_DEVEL=0)
add_library(theoraenc STATIC ${_enc_shared} ${_enc_uniq})
target_include_directories(theoraenc PRIVATE lib include "${OGG_INCLUDE_DIR}")
install(TARGETS theoradec theoraenc ARCHIVE DESTINATION lib LIBRARY DESTINATION lib)
install(DIRECTORY include/theora DESTINATION include)
