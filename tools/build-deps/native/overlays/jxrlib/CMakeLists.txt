cmake_minimum_required(VERSION 3.20)
# Hand-written cmake build for jxrlib (JPEG-XR, static) — upstream ships
# only a makefile-era build system.
project(jxrlib C)

set(SRC ${CMAKE_CURRENT_SOURCE_DIR})
add_library(jxrglue STATIC
    ${SRC}/jxrgluelib/JXRGlue.c
    ${SRC}/jxrgluelib/JXRGlueJxr.c
    ${SRC}/jxrgluelib/JXRGluePFC.c
    ${SRC}/jxrgluelib/JXRMeta.c)
add_library(jxr STATIC
    ${SRC}/image/sys/adapthuff.c
    ${SRC}/image/sys/image.c
    ${SRC}/image/sys/strcodec.c
    ${SRC}/image/sys/strPredQuant.c
    ${SRC}/image/sys/strTransform.c
    ${SRC}/image/sys/perfTimerANSI.c
    ${SRC}/image/decode/decode.c
    ${SRC}/image/decode/postprocess.c
    ${SRC}/image/decode/segdec.c
    ${SRC}/image/decode/strdec.c
    ${SRC}/image/decode/strdec_x86.c
    ${SRC}/image/decode/strInvTransform.c
    ${SRC}/image/decode/strPredQuantDec.c
    ${SRC}/image/decode/JXRTranscode.c
    ${SRC}/image/encode/encode.c
    ${SRC}/image/encode/strenc.c
    ${SRC}/image/encode/strenc_x86.c
    ${SRC}/image/encode/strFwdTransform.c
    ${SRC}/image/encode/strPredQuantEnc.c
    ${SRC}/image/encode/segenc.c)
foreach(t jxr jxrglue)
    target_include_directories(${t} PUBLIC ${SRC}/common/include
        PRIVATE ${SRC}/image/sys ${SRC}/jxrgluelib)
    target_compile_definitions(${t} PRIVATE _CRT_SECURE_NO_WARNINGS
        DISABLE_PERF_MEASUREMENT __ANSI__)
    target_compile_options(${t} PRIVATE -include ${SRC}/jxr_android_shim.h)
endforeach()
install(TARGETS jxr jxrglue ARCHIVE DESTINATION lib)
install(DIRECTORY ${SRC}/common/include/ DESTINATION include/jxrlib)
