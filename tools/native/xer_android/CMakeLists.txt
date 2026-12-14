cmake_minimum_required(VERSION 3.22.1)
project(xer_native_audio LANGUAGES CXX)

# Minimal Android-oriented build of the audio pieces used by tools/native.
# The full XER_AudioCore target intentionally is not reused here: it carries
# desktop-only devices, SDL, VST3, pthreadpool/fxdiv and FFTW/MKL dependencies.
# This target compiles the same public XER implementation files with the same
# include roots, but only the codec/DSP/FX subset needed on Android.

get_filename_component(XER_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
set(XER_DEPS_PREFIX "" CACHE PATH "xer_sync_dev install prefix (third_party/.xersync-build/prefix)")
if(ANDROID AND XER_DEPS_PREFIX AND EXISTS "${XER_DEPS_PREFIX}/${ANDROID_ABI}/include")
    # CI installs xer_sync_dev dependencies once per Android ABI below this
    # directory; local single-ABI builds may still use the prefix directly.
    set(XER_DEPS_PREFIX "${XER_DEPS_PREFIX}/${ANDROID_ABI}")
endif()

set(XER_NATIVE_AUDIO_SOURCES
    ${XER_ROOT}/src/async_io/log_and_debug/io_perf_counter.cc
    ${XER_ROOT}/src/async_io/log_and_debug/io_dump_helper.cc
    ${XER_ROOT}/src/async_io/sync_primitives/mutex_wrapper.cc
    ${XER_ROOT}/src/audio/dsp_algorithms/dsp_delay_line_circular.cc
    ${XER_ROOT}/src/audio/dsp_algorithms/dsp_biquad_processor.cc
    ${XER_ROOT}/src/audio/dsp_algorithms/dsp_windowing_functions.cc
    ${XER_ROOT}/src/audio/dsp_algorithms/dsp_pitch_shifter_granular.cc
    ${XER_ROOT}/src/audio/dsp_algorithms/dsp_oversampler.cc
    ${XER_ROOT}/src/audio/audio_core/audio_bit_depth_converter.cc
    ${XER_ROOT}/src/audio/effects_rack/fx_dynamics_compressor.cc
    ${XER_ROOT}/src/audio/effects_rack/fx_dynamics_limiter.cc
    ${XER_ROOT}/src/audio/effects_rack/fx_dynamics_gate.cc
    ${XER_ROOT}/src/audio/effects_rack/fx_dynamics_expander.cc
    ${XER_ROOT}/src/audio/effects_rack/fx_mod_chorus.cc
    ${XER_ROOT}/src/audio/effects_rack/fx_mod_flanger.cc
    ${XER_ROOT}/src/audio/effects_rack/fx_mod_extra.cc
    ${XER_ROOT}/src/audio/effects_rack/fx_mod_phaser.cc
    ${XER_ROOT}/src/audio/effects_rack/fx_reverb_algorithmic.cc
    ${XER_ROOT}/src/audio/effects_rack/fx_distortion_tube.cc
    ${XER_ROOT}/src/audio/effects_rack/fx_distortion_bitcrush.cc
    ${XER_ROOT}/src/audio/effects_rack/fx_eq_graphic.cc
    ${XER_ROOT}/src/audio/effects_rack/fx_eq_parametric.cc
    ${XER_ROOT}/src/audio/effects_rack/fx_pitch_auto_tune_correct.cc
    ${XER_ROOT}/src/audio/effects_rack/fx_voice_transformer.cc
    ${XER_ROOT}/src/audio/spatial_panorama/spatial_panorama_types.cc
    ${XER_ROOT}/src/audio/spatial_panorama/spatial_depth_map.cc
    ${XER_ROOT}/src/audio/spatial_panorama/spatial_hrtf_model.cc
    ${XER_ROOT}/src/audio/spatial_panorama/spatial_binaural_panner.cc
    ${XER_ROOT}/src/audio/spatial_panorama/spatial_panorama_renderer.cc
    ${XER_ROOT}/src/audio/spatial_panorama/fx_spatial_panorama.cc
    ${XER_ROOT}/src/audio/file_io_codecs/codec_wav_pcm.cc
    ${XER_ROOT}/src/audio/file_io_codecs/pcm_format.cc
)

set(XER_ANDROID_HAVE_ABSL OFF)
if(XER_DEPS_PREFIX AND EXISTS "${XER_DEPS_PREFIX}/include/absl/strings/ascii.h")
    set(XER_ANDROID_HAVE_ABSL ON)
    list(APPEND XER_NATIVE_AUDIO_SOURCES
        ${XER_ROOT}/src/helper/string_utils.cc
        ${XER_ROOT}/src/wrapper/ffmpeg/ffmpeg_engine_bridge.cc
        ${XER_ROOT}/src/audio/file_io_codecs/codec_ffmpeg_decode_helper.cc
        ${XER_ROOT}/src/audio/file_io_codecs/codec_ffmpeg_encode_helper.cc
        ${XER_ROOT}/src/audio/file_io_codecs/codec_mp3_lame.cc
        ${XER_ROOT}/src/audio/file_io_codecs/codec_ogg_vorbis.cc
    )
endif()

add_library(xer_native_audio STATIC ${XER_NATIVE_AUDIO_SOURCES})
target_compile_features(xer_native_audio PUBLIC cxx_std_23)
target_include_directories(xer_native_audio
    PUBLIC
        ${XER_ROOT}/src
        ${XER_ROOT}/src/audio
)
if(XER_DEPS_PREFIX)
    target_include_directories(xer_native_audio PUBLIC "${XER_DEPS_PREFIX}/include")
    target_link_directories(xer_native_audio PUBLIC "${XER_DEPS_PREFIX}/lib")
endif()
target_compile_options(xer_native_audio PRIVATE -Wall -Wextra -Wpedantic -O2)
target_compile_definitions(xer_native_audio PUBLIC
    XER_ANDROID_HAVE_COMPRESSED_CODECS=$<IF:$<BOOL:${XER_ANDROID_HAVE_ABSL}>,1,0>
    ENGINE_HAS_FFMPEG_AVFILTER=0
    ENGINE_HAS_FFMPEG_AVDEVICE=0
    ENGINE_HAS_ICU=0
)

# If an Android ABI FFmpeg build is present in the xer_sync_dev prefix, enable
# the real XER FFmpeg bridge. Without it the same XER codec facade remains
# linked and reports a clean backend-unavailable error for compressed formats.
if(XER_ANDROID_HAVE_ABSL AND XER_DEPS_PREFIX)
    find_path(XER_FFMPEG_INCLUDE_DIR libavcodec/avcodec.h
        PATHS "${XER_DEPS_PREFIX}/include" NO_DEFAULT_PATH)
    find_library(XER_AVFORMAT_LIBRARY NAMES avformat PATHS "${XER_DEPS_PREFIX}/lib" NO_DEFAULT_PATH)
    find_library(XER_AVCODEC_LIBRARY NAMES avcodec PATHS "${XER_DEPS_PREFIX}/lib" NO_DEFAULT_PATH)
    find_library(XER_AVUTIL_LIBRARY NAMES avutil PATHS "${XER_DEPS_PREFIX}/lib" NO_DEFAULT_PATH)
    find_library(XER_SWRESAMPLE_LIBRARY NAMES swresample PATHS "${XER_DEPS_PREFIX}/lib" NO_DEFAULT_PATH)
    if(XER_FFMPEG_INCLUDE_DIR AND XER_AVFORMAT_LIBRARY AND XER_AVCODEC_LIBRARY AND
       XER_AVUTIL_LIBRARY AND XER_SWRESAMPLE_LIBRARY)
        target_compile_definitions(xer_native_audio PUBLIC ENGINE_HAS_FFMPEG_BRIDGE=1)
        target_link_libraries(xer_native_audio PUBLIC
            ${XER_AVFORMAT_LIBRARY}
            ${XER_AVCODEC_LIBRARY}
            ${XER_SWRESAMPLE_LIBRARY}
            ${XER_AVUTIL_LIBRARY}
        )
    else()
        target_compile_definitions(xer_native_audio PUBLIC ENGINE_HAS_FFMPEG_BRIDGE=0)
    endif()

    find_package(absl CONFIG QUIET PATHS "${XER_DEPS_PREFIX}" NO_DEFAULT_PATH)
    if(TARGET absl::strings)
        target_link_libraries(xer_native_audio PUBLIC absl::strings)
    endif()
    if(TARGET absl::str_format)
        target_link_libraries(xer_native_audio PUBLIC absl::str_format)
    endif()
endif()

set_target_properties(xer_native_audio PROPERTIES POSITION_INDEPENDENT_CODE ON)
