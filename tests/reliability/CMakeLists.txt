cmake_minimum_required(VERSION 3.21)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(XerReliability LANGUAGES CXX)
    enable_testing()
endif()

find_package(Threads REQUIRED)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(config_dir "${CMAKE_CURRENT_BINARY_DIR}")
    file(CONFIGURE OUTPUT "${config_dir}/config.h" CONTENT "#define XER_PLATFORM_HYPEAI 0\n")
else()
    set(config_dir "${CMAKE_BINARY_DIR}/generated")
endif()
get_filename_component(src_root "../../src" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_LIST_DIR}")

# Compile production sources in isolation from optional backends.
function(reliability_test name)
    set(target "XER_Reliability_${name}")
    list(TRANSFORM ARGN PREPEND "${src_root}/")
    add_executable(${target} ${name}.cc ${ARGN})
    target_include_directories(${target} PRIVATE ${src_root} ${src_root}/ui ${config_dir})
    target_compile_features(${target} PRIVATE cxx_std_23)
    target_compile_definitions(${target} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(${target} PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
    set_target_properties(${target} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/bin")
    add_test(NAME ${target} COMMAND ${target})
    set_tests_properties(${target} PROPERTIES TIMEOUT 20)
endfunction()

reliability_test(io async_io/io_buffer_pool.cc async_io/async_task_queue.cc
    async_io/io_cache_manager.cc async_io/io_thread_pool.cc
    content/network/transport/transport_io_buffer.cc)
reliability_test(streams audio/audio_core/audio_fifo_queue.cc
    lunca/common/packet.cc media/base/seekable_buffer.cc)
reliability_test(pixels image/core/image_buffer.cc image/core/pixel_format.cc
    image/core/color_space.cc image/core/image_manager.cc
    image/effects/filters/color_matrix_filter.cc image/effects/vfx/displacement_map.cc
    video/frame.cc frame_render/frame_render.cc)

if(TARGET XER_NodeGraph)
    reliability_test(history flux/history/action_history.cc)
    target_link_libraries(XER_Reliability_history PRIVATE XER_NodeGraph)
else()
    reliability_test(history flux/history/action_history.cc node_graph/node_graph.cc
        node_graph/node_graph_history.cc node_graph/node_graph_registry.cc
        node_graph/node_graph_value.cc node_graph/node_graph_json.cc)
    target_compile_definitions(XER_Reliability_history PRIVATE XER_TEST_LOCAL_REGISTRY)
endif()

reliability_test(state ecosystem/ecosystem_manifest_args.cc error_handler/err_log_filter.cc
    flowscript/flow_script_env.cc sql/modern/query_builder.cc ui/motion/motion.cc
    watch/watch_change_detector.cc watch/watch_file_snapshot.cc platform/xer_hypecore.cc
    runtime_safety/safe_memory_guard.cc)
if(WIN32)
    target_link_libraries(XER_Reliability_state PRIVATE user32)
endif()

reliability_test(archives tz/tz.cc cef/cef_ext_scheme.cc packaging/pe_imports.cc)
reliability_test(contracts app/app_audio_processor.cc crash/crash_report.cc)

if(TARGET XER_Cache AND TARGET XER_Xer AND TARGET XER_NetClient)
    reliability_test(integration)
    target_link_libraries(XER_Reliability_integration PRIVATE XER_Cache XER_Xer XER_NetClient)
endif()

reliability_test(wav jni/xer_audio_analyzer.cc jni/xer_audio_file.cc
    audio/file_io_codecs/codec_wav_pcm.cc audio/audio_core/audio_bit_depth_converter.cc
    audio/dsp_algorithms/dsp_windowing_functions.cc async_io/log_and_debug/io_dump_helper.cc)
