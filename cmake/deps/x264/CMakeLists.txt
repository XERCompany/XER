cmake_minimum_required(VERSION 3.20)
# Hand-written cmake build for libx264 (static, 8+10 bit depth, nasm asm) —
# replaces the autoconf build entirely: no posix shell anywhere.
# Bitdepth-variant sources are compiled twice with -DBIT_DEPTH/-Dprivate_prefix,
# mirroring x264's own Makefile.
project(x264 C)

find_program(NASM_EXECUTABLE nasm REQUIRED)

set(SRC ${CMAKE_CURRENT_SOURCE_DIR})
# static config.h/x264_config.h generated for this fixed target live next to
# this file — copy them into the binary dir and force-include path order.
file(COPY ${CMAKE_CURRENT_SOURCE_DIR}/config.h
          ${CMAKE_CURRENT_SOURCE_DIR}/x264_config.h
     DESTINATION ${CMAKE_CURRENT_BINARY_DIR})

# ---- bitdepth-independent C ----
add_library(x264_base OBJECT
    ${SRC}/common/osdep.c ${SRC}/common/base.c ${SRC}/common/cpu.c
    ${SRC}/common/tables.c ${SRC}/common/win32thread.c ${SRC}/encoder/api.c)

# ---- bitdepth-variant C ----
set(BD_C
    common/bitstream.c common/cabac.c common/common.c common/dct.c
    common/deblock.c common/frame.c common/macroblock.c common/mc.c
    common/mvpred.c common/pixel.c common/predict.c common/quant.c
    common/rectangle.c common/set.c common/threadpool.c common/vlc.c
    common/x86/mc-c.c common/x86/predict-c.c
    encoder/analyse.c encoder/cabac.c encoder/cavlc.c encoder/encoder.c
    encoder/lookahead.c encoder/macroblock.c encoder/me.c
    encoder/ratecontrol.c encoder/set.c)

# ---- bitdepth-variant asm (x86_64 win64) ----
# upstream splits the sad kernels: sad-a.asm is bitdepth-8 only and
# sad16-a.asm is bitdepth-10 only — assembling both per depth produces
# duplicate x264_8_* symbols at archive link time.
set(BD_ASM
    bitstream-a cabac-a const-a dct-a dct-64 deblock-a mc-a mc-a2
    pixel-a predict-a quant-a trellis-64)
set(BD8_ASM sad-a)
set(BD10_ASM sad16-a)

set(NASM_INC -I${CMAKE_CURRENT_BINARY_DIR}/ -I${SRC}/ -I${SRC}/common/x86/)
# Upstream x264's configure hard-codes stack_alignment=16 for x86_64 —
# the Windows x64 ABI guarantees no more. x86inc.asm compares each
# routine's required alignment against this value and SKIPS its own
# stack realignment when required <= declared: with the bogus 64 here,
# the AVX2/AVX512 kernels ran their aligned movs on a 16-aligned stack
# and crashed nondeterministically (0xC0000005) depending on the rsp
# alignment of the calling thread.
set(NASM_DEF -DARCH_X86_64=1 -DSTACK_ALIGNMENT=16)

set(ASM_OBJS)
foreach(depth 8 10)
    if(depth EQUAL 8)
        set(hd 0)
        set(_depth_asm ${BD_ASM} ${BD8_ASM})
    else()
        set(hd 1)
        set(_depth_asm ${BD_ASM} ${BD10_ASM})
    endif()
    foreach(asm ${_depth_asm})
        set(obj ${CMAKE_CURRENT_BINARY_DIR}/asm/${asm}-${depth}.obj)
        add_custom_command(OUTPUT ${obj}
            COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/asm
            COMMAND ${NASM_EXECUTABLE} -f win64 ${NASM_INC} ${NASM_DEF}
                    -DHIGH_BIT_DEPTH=${hd} -DBIT_DEPTH=${depth}
                    -Dprivate_prefix=x264_${depth}
                    -o ${obj} ${SRC}/common/x86/${asm}.asm
            DEPENDS ${SRC}/common/x86/${asm}.asm
            VERBATIM)
        list(APPEND ASM_OBJS ${obj})
    endforeach()
endforeach()
# cpu-a is bitdepth-independent in the upstream build
set(CPU_OBJ ${CMAKE_CURRENT_BINARY_DIR}/asm/cpu-a.obj)
add_custom_command(OUTPUT ${CPU_OBJ}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/asm
    COMMAND ${NASM_EXECUTABLE} -f win64 ${NASM_INC} ${NASM_DEF}
            -o ${CPU_OBJ} ${SRC}/common/x86/cpu-a.asm
    DEPENDS ${SRC}/common/x86/cpu-a.asm
    VERBATIM)
list(APPEND ASM_OBJS ${CPU_OBJ})

function(x264_bd_variant depth out_var)
    set(objs)
    foreach(c ${BD_C})
        get_filename_component(name ${c} NAME_WE)
        get_filename_component(dir ${c} DIRECTORY)
        string(REPLACE "/" "_" dirflat ${dir})
        set(objlib x264_bd${depth}_${dirflat}_${name})
        add_library(${objlib} OBJECT ${SRC}/${c})
        target_include_directories(${objlib} PRIVATE ${SRC} ${CMAKE_CURRENT_BINARY_DIR})
        target_compile_definitions(${objlib} PRIVATE
            BIT_DEPTH=${depth} private_prefix=x264_${depth}
            HIGH_BIT_DEPTH=$<IF:$<BOOL:${depth}>,0,0>)
        if(depth EQUAL 10)
            target_compile_definitions(${objlib} PRIVATE HIGH_BIT_DEPTH=1)
        endif()
        target_compile_definitions(${objlib} PRIVATE HAVE_CONFIG_H)
        list(APPEND objs $<TARGET_OBJECTS:${objlib}>)
    endforeach()
    set(${out_var} ${objs} PARENT_SCOPE)
endfunction()

# hmm — simpler: two object libs with all BD_C at once
add_library(x264_bd8 OBJECT ${BD_C})
add_library(x264_bd10 OBJECT ${BD_C})
foreach(t x264_base x264_bd8 x264_bd10)
    target_include_directories(${t} PRIVATE ${SRC} ${CMAKE_CURRENT_BINARY_DIR})
    target_compile_definitions(${t} PRIVATE HAVE_CONFIG_H _CRT_SECURE_NO_WARNINGS)
endforeach()
target_compile_definitions(x264_bd8 PRIVATE BIT_DEPTH=8 private_prefix=x264_8 HIGH_BIT_DEPTH=0)
target_compile_definitions(x264_bd10 PRIVATE BIT_DEPTH=10 private_prefix=x264_10 HIGH_BIT_DEPTH=1)
# opencl stubs not needed (HAVE_OPENCL 0)
list(REMOVE_ITEM BD_C dummy)

add_library(x264 STATIC
    $<TARGET_OBJECTS:x264_base> $<TARGET_OBJECTS:x264_bd8>
    $<TARGET_OBJECTS:x264_bd10> ${ASM_OBJS})
target_include_directories(x264 PUBLIC ${SRC} ${CMAKE_CURRENT_BINARY_DIR})
# ffmpeg's configure maps -lx264 to libx264.lib explicitly (configure's msvc
# flag table), so the archive must carry the upstream lib prefix.
set_target_properties(x264 PROPERTIES OUTPUT_NAME libx264)

install(TARGETS x264 ARCHIVE DESTINATION lib)
install(FILES ${SRC}/x264.h ${CMAKE_CURRENT_BINARY_DIR}/x264_config.h
        DESTINATION include)
