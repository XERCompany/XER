cmake_minimum_required(VERSION 3.22.1)
project(xer_native_audio LANGUAGES C CXX)

# Android-oriented build of the portable XER implementation subset. The full
# desktop XER_AudioCore target intentionally is not reused here: it carries
# desktop-only devices, SDL, VST3, pthreadpool/fxdiv and MKL dependencies.
# Android uses the prefix FFTW build instead. Project libraries are mandatory
# and come from tools/build-deps/native in third_party/prefix-native/<abi>;
# there are no source-level fallback implementations for absl, range-v3, ICU,
# FFmpeg, V8, or the codec dependencies.

get_filename_component(XER_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
set(XER_DEPS_PREFIX "" CACHE PATH "Android deps prefix root (third_party/prefix-native)")
if(NOT ANDROID_ABI AND CMAKE_ANDROID_ARCH_ABI)
    set(ANDROID_ABI "${CMAKE_ANDROID_ARCH_ABI}")
endif()

if(NOT XER_DEPS_PREFIX AND EXISTS "${XER_ROOT}/third_party/prefix-native/${ANDROID_ABI}/include")
    set(XER_DEPS_PREFIX "${XER_ROOT}/third_party/prefix-native")
endif()
if(ANDROID AND XER_DEPS_PREFIX AND EXISTS "${XER_DEPS_PREFIX}/${ANDROID_ABI}/include")
    set(XER_DEPS_PREFIX "${XER_DEPS_PREFIX}/${ANDROID_ABI}")
endif()
if(NOT XER_DEPS_PREFIX OR NOT EXISTS "${XER_DEPS_PREFIX}/include")
    message(FATAL_ERROR
        "Android XER dependencies were not found. Build them with "
        "tools/native/scripts/Build-AndroidDeps.sh or pass "
        "-DXER_DEPS_PREFIX=<third_party/prefix-native>.")
endif()

# XER is a C++23 project; configure probes must run with the same standard
# as the JNI/library targets or generated feature macros will be stale.
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Generate the Android toolchain-specific config.h beside this ABI build.
# The committed tree contains only src/config.h.in; generated config.h files
# are build artifacts because header probes differ per platform/toolchain.
set(XER_CONFIG_ROOT "${XER_ROOT}")
set(XER_CONFIG_OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/config.h")
include("${XER_ROOT}/cmake/config_checks.cmake")

foreach(required_header
        absl/strings/ascii.h
        range/v3/algorithm/copy.hpp
        unicode/normalizer2.h
        re2/re2.h
        zlib.h
        libavcodec/avcodec.h)
    if(NOT EXISTS "${XER_DEPS_PREFIX}/include/${required_header}")
        message(FATAL_ERROR "Missing Android dependency header: ${XER_DEPS_PREFIX}/include/${required_header}")
    endif()
endforeach()

set(XER_NATIVE_AUDIO_SOURCES
    ${XER_ROOT}/src/async_io/log_and_debug/io_perf_counter.cc
    ${XER_ROOT}/src/async_io/log_and_debug/io_dump_helper.cc
    ${XER_ROOT}/src/async_io/sync_primitives/mutex_wrapper.cc
    ${XER_ROOT}/src/async_io/io_thread_pool.cc
    ${XER_ROOT}/src/audio/dsp_algorithms/dsp_delay_line_circular.cc
    ${XER_ROOT}/src/audio/dsp_algorithms/dsp_biquad_processor.cc
    ${XER_ROOT}/src/audio/dsp_algorithms/dsp_windowing_functions.cc
    ${XER_ROOT}/src/audio/dsp_algorithms/dsp_pitch_shifter_granular.cc
    ${XER_ROOT}/src/audio/dsp_algorithms/dsp_oversampler.cc
    ${XER_ROOT}/src/audio/audio_core/audio_bit_depth_converter.cc
    ${XER_ROOT}/src/audio/audio_core/audio_interleave_processor.cc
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
    ${XER_ROOT}/src/audio/effects_rack/custom_effect.cc
    ${XER_ROOT}/src/audio/effects_rack/custom_effect_accel.cc
    ${XER_ROOT}/src/audio/effects_rack/custom_effect_advanced_processing.cc
    ${XER_ROOT}/src/audio/effects_rack/custom_effect_algorithms.cc
    ${XER_ROOT}/src/audio/effects_rack/custom_effect_apply_multi.cc
    ${XER_ROOT}/src/audio/effects_rack/custom_effect_core.cc
    ${XER_ROOT}/src/audio/effects_rack/custom_effect_eq_engine.cc
    ${XER_ROOT}/src/audio/effects_rack/custom_effect_eq_lite.cc
    ${XER_ROOT}/src/audio/effects_rack/custom_effect_flow.cc
    ${XER_ROOT}/src/audio/effects_rack/custom_effect_fxdata.cc
    ${XER_ROOT}/src/audio/effects_rack/custom_effect_invoke.cc
    ${XER_ROOT}/src/audio/effects_rack/custom_effect_list.cc
    ${XER_ROOT}/src/audio/effects_rack/custom_effect_node.cc
    ${XER_ROOT}/src/audio/effects_rack/custom_effect_node_curve_line.cc
    ${XER_ROOT}/src/audio/effects_rack/custom_effect_node_wrapper.cc
    ${XER_ROOT}/src/audio/effects_rack/custom_effect_package.cc
    ${XER_ROOT}/src/audio/effects_rack/custom_effect_processor.cc
    ${XER_ROOT}/src/audio/effects_rack/custom_effect_struct.cc
    ${XER_ROOT}/src/audio/fx_customs/fx_customs_effect_builder.cc
    ${XER_ROOT}/src/audio/fx_customs/fx_customs_mastering_effects.cc
    ${XER_ROOT}/src/audio/fx_customs/fx_customs_presets.cc
    ${XER_ROOT}/src/audio/fx_customs/fx_customs_spatial.cc
    ${XER_ROOT}/src/audio/fx_customs/fx_customs_spatial_effects.cc
    ${XER_ROOT}/src/audio/fx_customs/fx_customs_vintage_effects.cc
    ${XER_ROOT}/src/audio/fx_customs/fx_customs_vocal_effects.cc
    ${XER_ROOT}/src/audio/synth_engine/synth_env_adsr.cc
    ${XER_ROOT}/src/audio/synth_engine/synth_env_multistage.cc
    ${XER_ROOT}/src/audio/synth_engine/synth_filter_ladder.cc
    ${XER_ROOT}/src/audio/synth_engine/synth_lfo_standard.cc
    ${XER_ROOT}/src/audio/synth_engine/synth_modulation_matrix.cc
    ${XER_ROOT}/src/audio/synth_engine/synth_osc_analog.cc
    ${XER_ROOT}/src/audio/synth_engine/synth_osc_fm.cc
    ${XER_ROOT}/src/audio/synth_engine/synth_osc_noise.cc
    ${XER_ROOT}/src/audio/synth_engine/synth_osc_wavetable.cc
    ${XER_ROOT}/src/audio/synth_engine/synth_piano_commuted.cc
    ${XER_ROOT}/src/audio/synth_engine/synth_polyphony_controller.cc
    ${XER_ROOT}/src/audio/synth_engine/synth_string_ks.cc
    ${XER_ROOT}/src/audio/synth_engine/synth_voice_manager.cc
    ${XER_ROOT}/src/audio/midi_sequencing/midi_automation_curve.cc
    ${XER_ROOT}/src/audio/midi_sequencing/midi_clock_generator.cc
    ${XER_ROOT}/src/audio/midi_sequencing/midi_controller_mapping.cc
    ${XER_ROOT}/src/audio/midi_sequencing/midi_event_dispatcher.cc
    ${XER_ROOT}/src/audio/midi_sequencing/midi_parser.cc
    ${XER_ROOT}/src/audio/midi_sequencing/midi_pattern_sequencer.cc
    ${XER_ROOT}/src/audio/midi_sequencing/midi_sysex_handler.cc
    ${XER_ROOT}/src/audio/plugin_wrappers/clap_external_plugin_host.cc
    ${XER_ROOT}/src/audio/plugin_wrappers/clap_host_interface.cc
    ${XER_ROOT}/src/audio/plugin_wrappers/plugin_builtin_host.cc
    ${XER_ROOT}/src/audio/plugin_wrappers/plugin_parameter_bridge.cc
    ${XER_ROOT}/src/audio/dsp_algorithms/dsp_fft_engine.cc
    ${XER_ROOT}/src/audio/spatial_panorama/spatial_panorama_types.cc
    ${XER_ROOT}/src/audio/spatial_panorama/spatial_depth_map.cc
    ${XER_ROOT}/src/audio/spatial_panorama/spatial_hrtf_model.cc
    ${XER_ROOT}/src/audio/spatial_panorama/spatial_binaural_panner.cc
    ${XER_ROOT}/src/audio/spatial_panorama/spatial_panorama_renderer.cc
    ${XER_ROOT}/src/audio/spatial_panorama/fx_spatial_panorama.cc
    ${XER_ROOT}/src/audio/file_io_codecs/codec_wav_pcm.cc
    ${XER_ROOT}/src/audio/file_io_codecs/pcm_format.cc
    ${XER_ROOT}/src/helper/string_utils.cc
    ${XER_ROOT}/src/helper/buffer.cc
    ${XER_ROOT}/src/helper/compression_codec.cc
    ${XER_ROOT}/src/helper/file_diff.cc
    ${XER_ROOT}/src/content/network/http/http_sync_request.cc
    ${XER_ROOT}/src/wrapper/ffmpeg/ffmpeg_engine_bridge.cc
    ${XER_ROOT}/src/wrapper/skia/skia_engine_bridge.cc
    ${XER_ROOT}/src/wrapper/skia/skia_engine_bridge_fx.cc
    ${XER_ROOT}/src/audio/file_io_codecs/codec_ffmpeg_decode_helper.cc
    ${XER_ROOT}/src/audio/file_io_codecs/codec_ffmpeg_encode_helper.cc
    ${XER_ROOT}/src/audio/file_io_codecs/codec_mp3_lame.cc
    ${XER_ROOT}/src/audio/file_io_codecs/codec_ogg_vorbis.cc
    ${XER_ROOT}/src/cache/cache_configuration.cc
    ${XER_ROOT}/src/cache/cache_entry.cc
    ${XER_ROOT}/src/cache/cache_manager.cc
    ${XER_ROOT}/src/cache/cache_storage.cc
    ${XER_ROOT}/src/cache/cache_utils.cc
    ${XER_ROOT}/src/cache/persistent_storage.cc
    ${XER_ROOT}/src/cache/temporary_storage.cc
    ${XER_ROOT}/src/content/passwordgen/password_generator.cc
    ${XER_ROOT}/src/sql/storage/sqlite_database.cc
    ${XER_ROOT}/src/tz/tz.cc
    ${XER_ROOT}/src/content/archive/archive_manager.cc
    ${XER_ROOT}/src/node_graph/node_graph.cc
    ${XER_ROOT}/src/node_graph/node_graph_builtins.cc
    ${XER_ROOT}/src/node_graph/node_graph_executor.cc
    ${XER_ROOT}/src/node_graph/node_graph_ext.cc
    ${XER_ROOT}/src/node_graph/node_graph_history.cc
    ${XER_ROOT}/src/node_graph/node_graph_json.cc
    ${XER_ROOT}/src/node_graph/node_graph_registry.cc
    ${XER_ROOT}/src/node_graph/node_graph_serializer.cc
    ${XER_ROOT}/src/node_graph/node_graph_value.cc
    ${XER_ROOT}/src/flux/core/flux_config.cc
    ${XER_ROOT}/src/flux/core/logger.cc
    ${XER_ROOT}/src/flux/terminal/terminal_buffer.cc
    ${XER_ROOT}/src/flux/terminal/terminal_emulator.cc
    ${XER_ROOT}/src/flux/terminal/terminal_interface.cc
    ${XER_ROOT}/src/flux/terminal/terminal_manager.cc
    ${XER_ROOT}/src/flux/terminal/terminal_output_renderer.cc
    ${XER_ROOT}/src/flux/terminal/terminal_size_detector.cc
    ${XER_ROOT}/src/image/core/color_space.cc
    ${XER_ROOT}/src/image/core/image_buffer.cc
    ${XER_ROOT}/src/image/core/image_descriptor.cc
    ${XER_ROOT}/src/image/core/pixel_format.cc
    ${XER_ROOT}/src/image/decoding/base_decoder.cc
    ${XER_ROOT}/src/image/decoding/decoder_factory.cc
    ${XER_ROOT}/src/image/decoding/magic_number_detector.cc
    ${XER_ROOT}/src/image/decoding/multi_page_decoder.cc
    ${XER_ROOT}/src/image/decoding/raster_decoder.cc
    ${XER_ROOT}/src/image/formats/exr_decoder.cc
    ${XER_ROOT}/src/image/formats/gif_decoder.cc
    ${XER_ROOT}/src/image/formats/heif_decoder.cc
    ${XER_ROOT}/src/image/formats/jpeg_decoder.cc
    ${XER_ROOT}/src/image/formats/png_decoder.cc
    ${XER_ROOT}/src/image/formats/psd_decoder.cc
    ${XER_ROOT}/src/image/formats/raw_cr2_decoder.cc
    ${XER_ROOT}/src/image/formats/tiff_decoder.cc
    ${XER_ROOT}/src/image/formats/webp_decoder.cc
    ${XER_ROOT}/src/image/io/image_loader.cc
    ${XER_ROOT}/src/image/io/image_saver.cc
    ${XER_ROOT}/src/image/tools/crop_tool.cc
    ${XER_ROOT}/src/image/tools/transform_tool.cc
    ${XER_ROOT}/src/content/mve/mve_analysis.cc
    ${XER_ROOT}/src/content/mve/mve_barcode.cc
    ${XER_ROOT}/src/content/mve/mve_contour.cc
    ${XER_ROOT}/src/content/mve/mve_document.cc
    ${XER_ROOT}/src/content/mve/mve_image.cc
    ${XER_ROOT}/src/content/mve/mve_preprocess.cc
    ${XER_ROOT}/src/content/mve/mve_homography.cc
    ${XER_ROOT}/src/content/mve/mve_reed_solomon.cc
    ${XER_ROOT}/src/content/mve/mve_qr.cc
    ${XER_ROOT}/src/content/mve/mve_qr_encode.cc
    ${XER_ROOT}/src/content/mve/mve_qr_art.cc
    ${XER_ROOT}/src/content/mve/cuda/mve_cuda.cc
)

add_library(xer_native_audio STATIC ${XER_NATIVE_AUDIO_SOURCES})
target_compile_features(xer_native_audio PUBLIC cxx_std_23)
target_include_directories(xer_native_audio
    PUBLIC
        ${XER_ROOT}/src
        ${XER_ROOT}/src/audio
        ${XER_DEPS_PREFIX}/include
        ${XER_CONFIG_INCLUDE_DIR}
)
target_compile_options(xer_native_audio PRIVATE -Wall -Wextra -Wpedantic -O2)
target_compile_definitions(xer_native_audio PUBLIC
    XER_ANDROID_HAVE_COMPRESSED_CODECS=1
    ENGINE_HAS_FFMPEG_BRIDGE=1
    ENGINE_HAS_FFMPEG_AVFILTER=1
    ENGINE_HAS_FFMPEG_AVDEVICE=1
    ENGINE_HAS_ICU=1
    U_STATIC_IMPLEMENTATION=1
    XER_IMAGE_ENABLE_SKIA_SVG=0
    XER_ANDROID_HAVE_V8=1
    ENGINE_HAS_FFTW3F=1
    ENGINE_HAS_SKIA_BRIDGE=1
    V8_31BIT_SMIS_ON_64BIT_ARCH=1
    V8_ENABLE_REGEXP_INTERPRETER_THREADED_DISPATCH=1
    V8_EMBEDDED_BUILTINS=1
)

# NativeScript's Android V8 monolith uses pointer compression on 64-bit ABIs.
# The embedder must use the same object layout macros or V8 aborts during
# isolate initialization with an embedder/V8 configuration mismatch.
if(ANDROID_ABI STREQUAL "arm64-v8a" OR ANDROID_ABI STREQUAL "x86_64")
    target_compile_definitions(xer_native_audio PUBLIC V8_COMPRESS_POINTERS=1)
endif()

find_package(absl CONFIG REQUIRED PATHS "${XER_DEPS_PREFIX}" NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH)
find_package(re2 CONFIG QUIET PATHS "${XER_DEPS_PREFIX}" NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH)
find_package(range-v3 CONFIG QUIET PATHS "${XER_DEPS_PREFIX}" NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH)

function(xer_require_library out_var)
    find_library(${out_var} NAMES ${ARGN} PATHS "${XER_DEPS_PREFIX}/lib" NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH REQUIRED)
    set(${out_var} "${${out_var}}" PARENT_SCOPE)
endfunction()

xer_require_library(XER_AVFORMAT_LIBRARY avformat)
xer_require_library(XER_AVCODEC_LIBRARY avcodec)
xer_require_library(XER_AVUTIL_LIBRARY avutil)
xer_require_library(XER_AVFILTER_LIBRARY avfilter)
xer_require_library(XER_POSTPROC_LIBRARY postproc)
xer_require_library(XER_AVXERSOCKET_LIBRARY avxersocket)
xer_require_library(XER_AVDEVICE_LIBRARY avdevice)
xer_require_library(XER_SWRESAMPLE_LIBRARY swresample)
xer_require_library(XER_SWSCALE_LIBRARY swscale)
xer_require_library(XER_OPENSSL_SSL_LIBRARY ssl)
xer_require_library(XER_OPENSSL_CRYPTO_LIBRARY crypto)
xer_require_library(XER_ZLIB_LIBRARY z)
xer_require_library(XER_ICUUC_LIBRARY icuuc)
xer_require_library(XER_ICUDATA_LIBRARY icudata)
xer_require_library(XER_ARCHIVE_LIBRARY archive)
xer_require_library(XER_X264_LIBRARY x264)
xer_require_library(XER_X265_LIBRARY x265)
xer_require_library(XER_LAME_LIBRARY mp3lame lame)
xer_require_library(XER_VORBIS_LIBRARY vorbis)
xer_require_library(XER_VORBISENC_LIBRARY vorbisenc)
xer_require_library(XER_OGG_LIBRARY ogg)
xer_require_library(XER_OPUS_LIBRARY opus)
xer_require_library(XER_WEBPDEMUX_LIBRARY webpdemux)
xer_require_library(XER_WEBPMUX_LIBRARY webpmux)
xer_require_library(XER_WEBP_LIBRARY webp)
xer_require_library(XER_SHARPYUV_LIBRARY sharpyuv)
xer_require_library(XER_AOM_LIBRARY aom)
xer_require_library(XER_OPENJPEG_LIBRARY openjp2)
xer_require_library(XER_FREETYPE_LIBRARY freetype)
xer_require_library(XER_FONTCONFIG_LIBRARY fontconfig)
xer_require_library(XER_HARFBUZZ_LIBRARY harfbuzz)
xer_require_library(XER_XML2_LIBRARY xml2)
xer_require_library(XER_LZMA_LIBRARY lzma)
xer_require_library(XER_BZIP2_LIBRARY bz2)
xer_require_library(XER_LZ4_LIBRARY lz4)
xer_require_library(XER_ZSTD_LIBRARY zstd)
xer_require_library(XER_EXPAT_LIBRARY expat)
xer_require_library(XER_CURL_LIBRARY curl)
xer_require_library(XER_SQLITE_LIBRARY sqlite3)
xer_require_library(XER_V8_LIBRARY v8_monolith)
xer_require_library(XER_FFTW3F_LIBRARY fftw3f)
xer_require_library(XER_SKIA_LIBRARY skia)
xer_require_library(XER_PNG_LIBRARY png png16)
xer_require_library(XER_JPEG_LIBRARY jpeg jpeg-static)
xer_require_library(XER_BROTLI_DEC_LIBRARY brotlidec)
xer_require_library(XER_BROTLI_COMMON_LIBRARY brotlicommon)

# Static codec libraries have cyclic cross-references; repeating the FFmpeg
# group is intentional and portable for both GNU-like and Android lld linkers.
target_link_libraries(xer_native_audio PUBLIC
    absl::strings
    absl::str_format
    ${XER_AVDEVICE_LIBRARY}
    ${XER_AVFILTER_LIBRARY}
    ${XER_POSTPROC_LIBRARY}
    ${XER_AVXERSOCKET_LIBRARY}
    ${XER_AVFORMAT_LIBRARY}
    ${XER_AVCODEC_LIBRARY}
    ${XER_SWRESAMPLE_LIBRARY}
    ${XER_SWSCALE_LIBRARY}
    ${XER_AVUTIL_LIBRARY}
    ${XER_X264_LIBRARY}
    ${XER_X265_LIBRARY}
    ${XER_LAME_LIBRARY}
    ${XER_VORBISENC_LIBRARY}
    ${XER_VORBIS_LIBRARY}
    ${XER_OGG_LIBRARY}
    ${XER_OPUS_LIBRARY}
    ${XER_WEBPDEMUX_LIBRARY}
    ${XER_WEBPMUX_LIBRARY}
    ${XER_WEBP_LIBRARY}
    ${XER_SHARPYUV_LIBRARY}
    ${XER_AOM_LIBRARY}
    ${XER_OPENJPEG_LIBRARY}
    ${XER_FREETYPE_LIBRARY}
    ${XER_FONTCONFIG_LIBRARY}
    ${XER_HARFBUZZ_LIBRARY}
    ${XER_SKIA_LIBRARY}
    ${XER_HARFBUZZ_LIBRARY}
    ${XER_FONTCONFIG_LIBRARY}
    ${XER_FREETYPE_LIBRARY}
    ${XER_PNG_LIBRARY}
    ${XER_JPEG_LIBRARY}
    ${XER_BROTLI_DEC_LIBRARY}
    ${XER_BROTLI_COMMON_LIBRARY}
    ${XER_AVDEVICE_LIBRARY}
    ${XER_AVFILTER_LIBRARY}
    ${XER_POSTPROC_LIBRARY}
    ${XER_AVXERSOCKET_LIBRARY}
    ${XER_AVFORMAT_LIBRARY}
    ${XER_AVCODEC_LIBRARY}
    ${XER_SWRESAMPLE_LIBRARY}
    ${XER_SWSCALE_LIBRARY}
    ${XER_AVUTIL_LIBRARY}
    ${XER_OPENSSL_SSL_LIBRARY}
    ${XER_OPENSSL_CRYPTO_LIBRARY}
    ${XER_CURL_LIBRARY}
    ${XER_SQLITE_LIBRARY}
    ${XER_V8_LIBRARY}
    ${XER_FFTW3F_LIBRARY}
    ${XER_ARCHIVE_LIBRARY}
    ${XER_XML2_LIBRARY}
    ${XER_LZMA_LIBRARY}
    ${XER_BZIP2_LIBRARY}
    ${XER_LZ4_LIBRARY}
    ${XER_ZSTD_LIBRARY}
    ${XER_EXPAT_LIBRARY}
    ${XER_ZLIB_LIBRARY}
    ${XER_ICUUC_LIBRARY}
    ${XER_ICUDATA_LIBRARY}
    m
    dl
    mediandk
    camera2ndk
)

if(TARGET re2::re2)
    target_link_libraries(xer_native_audio PUBLIC re2::re2)
elseif(TARGET re2)
    target_link_libraries(xer_native_audio PUBLIC re2)
else()
    xer_require_library(XER_RE2_LIBRARY re2)
    target_link_libraries(xer_native_audio PUBLIC ${XER_RE2_LIBRARY})
endif()
if(TARGET range-v3::range-v3)
    target_link_libraries(xer_native_audio PUBLIC range-v3::range-v3)
elseif(TARGET range-v3)
    target_link_libraries(xer_native_audio PUBLIC range-v3)
endif()

set_target_properties(xer_native_audio PROPERTIES POSITION_INDEPENDENT_CODE ON)
