cmake_minimum_required(VERSION 3.20)
project(flite VERSION 2.2 LANGUAGES C)

# flite upstream is autotools with per-directory makefiles; this overlay mirrors
# the library split ffmpeg expects: core + cmulex/usenglish + the cmu voices.
# audio backends are compile-time optional — only au_none/au_win survive on
# windows, the unix backends (alsa/oss/pulse/sun/palmos/wince) are excluded.
set(FLITE_CORE_DIRS cg hrg lexicon regex speechutils stats synth utils wavesynth)
set(FLITE_SRCS "")
foreach(d IN LISTS FLITE_CORE_DIRS)
    file(GLOB d_srcs "${CMAKE_CURRENT_SOURCE_DIR}/src/${d}/*.c")
    list(APPEND FLITE_SRCS ${d_srcs})
endforeach()
file(GLOB FLITE_AUDIO "${CMAKE_CURRENT_SOURCE_DIR}/src/audio/*.c")
list(FILTER FLITE_AUDIO EXCLUDE REGEX "au_alsa|au_oss|au_pulseaudio|au_sun|au_palmos|au_wince|au_streaming|au_command")
list(APPEND FLITE_SRCS ${FLITE_AUDIO})
# upstream picks exactly one cst_file backend through configure; stdio is the
# portable one, palmos/wince are dead platforms.
list(FILTER FLITE_SRCS EXCLUDE REGEX "cst_file_palmos|cst_file_wince")
# mmap: win32 variant matches the target, posix needs sys/mman.h. cst_url and
# the client/server streaming helpers are optional flite extras ffmpeg never
# calls into (and cst_url includes <WinSock.h> with the wrong case for the
# case-sensitive cross sysroot).
list(FILTER FLITE_SRCS EXCLUDE REGEX "cst_mmap_posix|cst_url|auclient|auserver")
add_library(flite STATIC ${FLITE_SRCS})
target_include_directories(flite PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_definitions(flite PRIVATE _CRT_SECURE_NO_WARNINGS CST_AUDIO_NONE)

foreach(voice IN ITEMS cmulex usenglish cmu_time_awb cmu_us_awb cmu_us_kal
        cmu_us_kal16 cmu_us_rms cmu_us_slt cmu_grapheme_lang cmu_grapheme_lex
        cmu_indic_lang cmu_indic_lex)
    file(GLOB v_srcs "${CMAKE_CURRENT_SOURCE_DIR}/lang/${voice}/*.c")
    # huffman/byte tables are #included by the lexicon driver, not standalone TUs
    list(FILTER v_srcs EXCLUDE REGEX "huff_table|num_bytes|_raw")
    if(v_srcs)
        add_library(flite_${voice} STATIC ${v_srcs})
        target_include_directories(flite_${voice} PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}/lang/usenglish" "${CMAKE_CURRENT_SOURCE_DIR}/lang/cmulex")
        target_compile_definitions(flite_${voice} PRIVATE _CRT_SECURE_NO_WARNINGS)
        install(TARGETS flite_${voice} ARCHIVE DESTINATION lib)
    endif()
endforeach()
install(TARGETS flite ARCHIVE DESTINATION lib)
file(GLOB FLITE_HDRS "${CMAKE_CURRENT_SOURCE_DIR}/include/*.h")
install(FILES ${FLITE_HDRS} DESTINATION include/flite)
