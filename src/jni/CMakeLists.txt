cmake_minimum_required(VERSION 3.22.1)
project(xer_android_sdk LANGUAGES CXX)

# Reusable Android JNI SDK for XER audio. This library intentionally exposes a
# small stable surface to apps while implementation delegates to XER::Audio::FX
# and XER::Audio::CodecIO through xer_native_audio.

get_filename_component(XER_ROOT "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)

if(NOT TARGET xer_native_audio)
    add_subdirectory(${XER_ROOT}/tools/native/xer_android xer_native_audio)
endif()

add_library(xer_android_sdk STATIC
    xer_audio_file.cc
    xer_effect_chain.cc
    xer_audio_analyzer.cc
    xer_fx_lab.cc
    xer_spatial_audio.cc
    xer_voice_transform.cc
    xer_audio_player.cc
    xer_player_shared.cc
)

target_compile_features(xer_android_sdk PUBLIC cxx_std_23)
target_include_directories(xer_android_sdk
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${XER_ROOT}/src
        ${XER_ROOT}/src/audio
)
target_link_libraries(xer_android_sdk PUBLIC xer_native_audio)

set(XER_JNI_MODULE_SOURCES
    xer_jni_common.cc
    xer_native_api.cc
    xer_catalog_api.cc
    xer_dispatcher_api.cc
    xer_text_api.cc
    xer_encoding_api.cc
    xer_files_api.cc
    xer_network_api.cc
    xer_sql_api.cc
    xer_tz_api.cc
    xer_cache_api.cc
    xer_buffer_api.cc
    xer_terminal_api.cc
    xer_compression_api.cc
    xer_diff_api.cc
    xer_passwords_api.cc
    xer_archive_api.cc
    xer_graph_api.cc
    xer_image_api.cc
    xer_mve_api.cc
    xer_audio_api.cc
    xer_audio_fx_custom_api.cc
    xer_audio_synth_api.cc
    xer_audio_midi_api.cc
    xer_media_api.cc
    xer_skia_api.cc
    xer_v8_runtime.cc
    xer_v8_api.cc
)

# Object library rather than a static archive: object files are injected into
# every app shared library, so the JNI entry symbols in xer_native_api.cc can
# never be discarded as unreferenced archive members.
add_library(xer_jni_modules OBJECT ${XER_JNI_MODULE_SOURCES})
target_compile_features(xer_jni_modules PUBLIC cxx_std_23)
target_include_directories(xer_jni_modules
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${XER_ROOT}/src
        ${XER_ROOT}/src/audio
)
target_link_libraries(xer_jni_modules PRIVATE xer_native_audio)
target_compile_options(xer_jni_modules PRIVATE -Wall -Wextra -Wpedantic -O2)
set_target_properties(xer_jni_modules PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_options(xer_android_sdk PRIVATE -Wall -Wextra -Wpedantic -O2)
set_target_properties(xer_android_sdk PROPERTIES POSITION_INDEPENDENT_CODE ON)

# Apps add xer_jni_api.cc directly to their shared library target. JNI symbols
# are discovered dynamically by Android and must not be garbage-collected as an
# unreferenced object inside this static SDK archive.
