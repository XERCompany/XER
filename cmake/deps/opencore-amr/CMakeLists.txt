cmake_minimum_required(VERSION 3.20)
project(opencore-amr VERSION 0.1.6 LANGUAGES C CXX)

# opencore-amr upstream is autotools over the PacketVideo OpenCORE tree; this
# overlay compiles the amr_nb (decoder+encoder) and amr_wb (decoder) libraries
# with the upstream makefile exclusions.
set(AMRNB_BASE "${CMAKE_CURRENT_SOURCE_DIR}/opencore/codecs_v2/audio/gsm_amr/amr_nb")
set(AMRWB_BASE "${CMAKE_CURRENT_SOURCE_DIR}/opencore/codecs_v2/audio/gsm_amr/amr_wb")

file(GLOB AMRNB_DEC "${AMRNB_BASE}/dec/src/*.cpp")
file(GLOB AMRNB_ENC "${AMRNB_BASE}/enc/src/*.cpp")
file(GLOB AMRNB_COMMON "${AMRNB_BASE}/common/src/*.cpp")
# excluded upstream: the pv wrapper units the library replaces, and helper
# sources the makefiles comment out.
list(FILTER AMRNB_DEC EXCLUDE REGEX "decoder_gsm_amr|pvgsmamrdecoder")
list(FILTER AMRNB_ENC EXCLUDE REGEX "gsmamr_encoder_wrapper")
list(FILTER AMRNB_COMMON EXCLUDE REGEX "bits2prm|copy\\.cpp|div_32|l_abs|r_fft|vad1|vad2")

add_library(opencore-amrnb STATIC
    amrnb/wrapper.cpp ${AMRNB_DEC} ${AMRNB_ENC} ${AMRNB_COMMON})
target_include_directories(opencore-amrnb PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/amrnb"
    PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/oscl"
    "${AMRNB_BASE}/dec/src" "${AMRNB_BASE}/dec/include"
    "${AMRNB_BASE}/enc/src" "${AMRNB_BASE}/common/include"
    "${AMRNB_BASE}/common/dec/include" "${CMAKE_CURRENT_SOURCE_DIR}/opencore/codecs_v2/audio/gsm_amr/common/dec/include")
target_compile_definitions(opencore-amrnb PRIVATE _CRT_SECURE_NO_WARNINGS)

file(GLOB AMRWB_DEC "${AMRWB_BASE}/dec/src/*.cpp")
list(FILTER AMRWB_DEC EXCLUDE REGEX "/decoder_amr_wb\\.cpp")
add_library(opencore-amrwb STATIC amrwb/wrapper.cpp ${AMRWB_DEC})
target_include_directories(opencore-amrwb PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/amrwb"
    PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/oscl"
    "${AMRWB_BASE}/dec/src" "${AMRWB_BASE}/dec/include" "${CMAKE_CURRENT_SOURCE_DIR}/opencore/codecs_v2/audio/gsm_amr/common/dec/include")
target_compile_definitions(opencore-amrwb PRIVATE _CRT_SECURE_NO_WARNINGS)

install(TARGETS opencore-amrnb opencore-amrwb ARCHIVE DESTINATION lib)
install(FILES amrnb/interf_dec.h amrnb/interf_enc.h DESTINATION include/opencore-amrnb)
install(FILES amrwb/dec_if.h amrwb/if_rom.h DESTINATION include/opencore-amrwb)
