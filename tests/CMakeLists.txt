add_executable(XER_UI_Tests
    ui/test_main.cc
    ui/test_harness.h
    ui/theme_widget_tree_tests.cc
    ui/native_window_tests.cc
    ui/flux_backend_tests.cc
    ui/interactive_widget_tests.cc
    ui/presentation_widget_tests.cc
    ui/flex_layout_tests.cc
    ui/widget_geometry_tests.cc
    ui/label_focus_tests.cc
    ui/ffmpeg_avatar_tests.cc
    ui/ffmpeg_video_decode_tests.cc
    ui/ffmpeg_audio_tap_tests.cc
    ui/ffmpeg_av_mux_tests.cc
    ui/style_host_tests.cc
    ui/render_store_tests.cc
    ui/renderer_provider_tests.cc
    ui/request_animation_tests.cc
    ui/anime_girl_tests.cc
)

target_link_libraries(XER_UI_Tests
    PRIVATE
        XER_UI_Core
        XER_UI_Flux
        XER_Flux_Core
        XER_Helper
)

target_compile_features(XER_UI_Tests PRIVATE cxx_std_23)

add_test(NAME XER_UI_Tests COMMAND XER_UI_Tests)

add_executable(XER_SecurityFlash_Smoke security_flash_smoke.cc)
target_link_libraries(XER_SecurityFlash_Smoke PRIVATE XER_SecurityFlash)
target_compile_features(XER_SecurityFlash_Smoke PRIVATE cxx_std_23)
add_test(NAME XER_SecurityFlash_Smoke COMMAND XER_SecurityFlash_Smoke)

add_subdirectory(mve)
add_subdirectory(cef)

add_executable(XER_ContentApps_Smoke content_apps_smoke.cc)
target_link_libraries(XER_ContentApps_Smoke PRIVATE
    XER_ContentModel3D
    XER_ContentModelDiff
    XER_ContentFormatConv
    XER_ContentPasswordGen
    XER_ContentSim
    XER_ContentNetTest
    XER_Network
    XER_Helper
)
target_include_directories(XER_ContentApps_Smoke PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_compile_features(XER_ContentApps_Smoke PRIVATE cxx_std_23)
add_test(NAME XER_ContentApps_Smoke COMMAND XER_ContentApps_Smoke)

add_executable(XER_Media_Smoke media_smoke.cc)
target_link_libraries(XER_Media_Smoke PRIVATE XER_Media XER_Video XER_ContentCSS)
target_compile_definitions(XER_Media_Smoke PRIVATE
    XER_TEST_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_include_directories(XER_Media_Smoke PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_compile_features(XER_Media_Smoke PRIVATE cxx_std_23)
add_test(NAME XER_Media_Smoke COMMAND XER_Media_Smoke)

add_executable(XER_AudioSpatialPcm_Smoke audio_spatial_pcm_smoke.cc)
target_link_libraries(XER_AudioSpatialPcm_Smoke PRIVATE XER_AudioCore)
target_include_directories(XER_AudioSpatialPcm_Smoke PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_compile_features(XER_AudioSpatialPcm_Smoke PRIVATE cxx_std_23)
add_test(NAME XER_AudioSpatialPcm_Smoke COMMAND XER_AudioSpatialPcm_Smoke)

add_executable(XER_DspInvariants_Smoke dsp_invariants_smoke.cc)
target_link_libraries(XER_DspInvariants_Smoke PRIVATE XER_AudioCore)
target_include_directories(XER_DspInvariants_Smoke PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_compile_features(XER_DspInvariants_Smoke PRIVATE cxx_std_23)
add_test(NAME XER_DspInvariants_Smoke COMMAND XER_DspInvariants_Smoke)

# Dawn's D3D12 backend loads d3dcompiler_47.dll / dxcompiler.dll /
# dxil.dll through its runtime search paths (module dir, exe dir).
# Ship the Windows SDK copies next to the exe.
if(WIN32)
    foreach(_d3d_dll IN ITEMS d3dcompiler_47.dll dxcompiler.dll dxil.dll)
        file(GLOB _d3dcompiler_candidates
            "C:/Program Files (x86)/Windows Kits/10/bin/*/x64/${_d3d_dll}")
        if(_d3dcompiler_candidates)
            list(SORT _d3dcompiler_candidates COMPARE NATURAL)
            list(GET _d3dcompiler_candidates -1 _d3dcompiler_dll)
            add_custom_command(TARGET XER_ContentApps_Smoke POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${_d3dcompiler_dll}"
                    "$<TARGET_FILE_DIR:XER_ContentApps_Smoke>")
        endif()
    endforeach()
endif()

# XER_Video smoke — first real consumer of the (formerly orphan) video
# pipeline lib. MSVC-gated like the rest of the video path; the test
# itself also skips FFmpeg-backed checks when the bridge is stubbed.
if(MSVC)
    add_executable(XER_Video_Smoke video/xer_video_smoke.cc)
    target_link_libraries(XER_Video_Smoke PRIVATE XER_Video)
    target_compile_features(XER_Video_Smoke PRIVATE cxx_std_23)
    add_test(NAME XER_Video_Smoke COMMAND XER_Video_Smoke)
endif()

# VideoEditor headless core — model/history/store/catalog/poster unit
# tests. Plain-assert style like XER_Video_Smoke; FFmpeg-backed checks
# self-skip via XER::Bridge::FFmpeg::IsAvailable(). Registered
# unconditionally: XER_VideoEditor_Core's FFmpeg deps degrade to stubs
# off-Windows and unused XER_Video objects are never pulled from the
# static lib (if a non-MSVC link ever breaks, gate with if(MSVC) like
# XER_Video_Smoke).
add_executable(XER_VideoEditor_Tests
    video/video_editor_test_util.h
    video/video_editor_test_main.cc
    video/video_editor_model_tests.cc
    video/video_editor_history_tests.cc
    video/video_editor_store_tests.cc
    video/video_editor_catalog_tests.cc
    video/video_editor_poster_tests.cc
    video/video_editor_decoder_tests.cc
    video/video_editor_compositor_tests.cc
    video/video_editor_compositor2_tests.cc
    video/video_editor_mixer_tests.cc
    video/video_editor_export_tests.cc
    video/video_editor_export_preset_tests.cc
    video/video_editor_vst3_tests.cc
    video/video_editor_audio_edit_tests.cc
    video/video_editor_lab_tests.cc
    video/video_editor_lab2_tests.cc
    video/video_editor_playback_tests.cc
    video/video_editor_ops_tests.cc
    video/video_editor_generated_export_tests.cc
    video/video_editor_model2_tests.cc
    video/video_editor_timecode_tests.cc
    video/video_editor_autosave_tests.cc
    video/video_editor_media_prep_tests.cc
    video/video_editor_source_edit_tests.cc
    video/plugin_host_tests.cc
    video/app_runtime_tests.cc
    video/script_host_tests.cc
    video/net_client_tests.cc
    video/ext_host_tests.cc
)
target_link_libraries(XER_VideoEditor_Tests PRIVATE XER_VideoEditor_Core)
target_compile_features(XER_VideoEditor_Tests PRIVATE cxx_std_23)
# The app_runtime boot tests read deployed bin/assets — keep the copy
# fresh even when only the tests target is built (the copy target is
# defined inside the WIN32 UI block, so guard it).
if(TARGET video_editor_assets)
    add_dependencies(XER_VideoEditor_Tests video_editor_assets)
endif()
add_test(NAME XER_VideoEditor_Tests COMMAND XER_VideoEditor_Tests)

# content/opendialog — headless selftest (filter parsing, option
# validation, Result plumbing). Interactive COM dialogs run manually via
# XER_OpenDialog_Smoke --dlg-open|--dlg-save|--dlg-dir|--dlg-dir-write.
add_executable(XER_OpenDialog_Smoke opendialog_smoke.cc)
target_link_libraries(XER_OpenDialog_Smoke PRIVATE
    XER_ContentOpenDialog
    XER_Helper
)
target_include_directories(XER_OpenDialog_Smoke PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_compile_features(XER_OpenDialog_Smoke PRIVATE cxx_std_23)
add_test(NAME XER_OpenDialog_Smoke COMMAND XER_OpenDialog_Smoke)

# Exercise the same process-wide pool across media and conversion, even in YA builds.
add_executable(XER_AsyncIO_Regression
    async_io_regression.cc
    ../src/media/demuxer/async_data_source.cc
    ../src/media/demuxer/file_data_source.cc
    ../src/video/frame.cc
    ../src/video/clip_frame_cache.cc
    ../tools/video_editor/l2_frame_cache.cc)
target_compile_features(XER_AsyncIO_Regression PRIVATE cxx_std_23)
target_include_directories(XER_AsyncIO_Regression PRIVATE
    ../src ../src/video ../tools/video_editor)
target_link_libraries(XER_AsyncIO_Regression PRIVATE XER_AsyncIO XER_Cache XER_Helper XER_AudioCore)
if(TARGET XER_ContentFormatConv)
    target_link_libraries(XER_AsyncIO_Regression PRIVATE XER_ContentFormatConv)
    target_compile_definitions(XER_AsyncIO_Regression PRIVATE XER_TEST_FORMATCONV=1)
endif()
add_test(NAME XER_AsyncIO_Regression COMMAND XER_AsyncIO_Regression)
set_tests_properties(XER_AsyncIO_Regression PROPERTIES TIMEOUT 45
    ENVIRONMENT "ENGINE_ASYNC_IO_WORKERS=2")

add_executable(XER_Chat_Loopback chat_loopback.cc)
target_compile_features(XER_Chat_Loopback PRIVATE cxx_std_23)
target_link_libraries(XER_Chat_Loopback PRIVATE XER_OpenAI)
add_test(NAME XER_Chat_Loopback COMMAND XER_Chat_Loopback)
set_tests_properties(XER_Chat_Loopback PROPERTIES TIMEOUT 30
    ENVIRONMENT "ENGINE_ASYNC_IO_WORKERS=1")

add_executable(XER_Encode_Smoke xer_encode_smoke.cc)
target_link_libraries(XER_Encode_Smoke PRIVATE XER_Xer)
add_test(NAME XER_Encode_Smoke COMMAND XER_Encode_Smoke)

if(WIN32 AND TARGET XERJavaScript)
    add_executable(XER_ResourceGuard resource_guard_windows.cc)
    target_link_libraries(XER_ResourceGuard PRIVATE XERJavaScript)
    add_test(NAME XER_ResourceGuard COMMAND XER_ResourceGuard)
endif()

if(TARGET V8::V8)
    add_executable(XER_FlowScript_Imports v8_smoke.cc)
    if(TARGET XERJavaScript)
        target_link_libraries(XER_FlowScript_Imports PRIVATE XERJavaScript)
    else()
        # V8 may be available through the editor even with the main bridge disabled.
        target_sources(XER_FlowScript_Imports PRIVATE ../src/flowscript/flow_script_import_module.cc)
    endif()
    target_include_directories(XER_FlowScript_Imports PRIVATE ../src)
    target_compile_features(XER_FlowScript_Imports PRIVATE cxx_std_23)
    target_compile_definitions(XER_FlowScript_Imports PRIVATE XER_TEST_IMPORTS=1)
    target_link_libraries(XER_FlowScript_Imports PRIVATE V8::V8)
    add_test(NAME XER_FlowScript_Imports COMMAND XER_FlowScript_Imports)
else()
    message(STATUS "FlowScript ImportModule smoke unavailable: missing V8::V8")
endif()

add_executable(XER_Cache_Regression cache_regression.cc)
target_compile_features(XER_Cache_Regression PRIVATE cxx_std_23)
target_link_libraries(XER_Cache_Regression PRIVATE XER_AudioCore XER_Network XER_Cache XER_Helper)
add_test(NAME XER_Cache_Regression COMMAND XER_Cache_Regression)

set_tests_properties(XER_Encode_Smoke XER_Cache_Regression XER_DspInvariants_Smoke
    XER_AudioSpatialPcm_Smoke PROPERTIES LABELS "headless;fast" TIMEOUT 60)
set_tests_properties(XER_Media_Smoke XER_SecurityFlash_Smoke XER_AsyncIO_Regression
    PROPERTIES LABELS "headless")
set_tests_properties(XER_Chat_Loopback PROPERTIES LABELS "headless;network;loopback")
set_tests_properties(XER_UI_Tests PROPERTIES LABELS "gui")
set_tests_properties(XER_ContentApps_Smoke PROPERTIES LABELS "integration;network;gpu")
foreach(t XER_ResourceGuard XER_FlowScript_Imports)
    if(TEST ${t})
        set_tests_properties(${t} PROPERTIES LABELS "headless;v8")
    endif()
endforeach()
if(TEST XER_OpenDialog_Smoke)
    set_tests_properties(XER_OpenDialog_Smoke PROPERTIES LABELS "headless")
endif()
if(TEST XER_Video_Smoke)
    set_tests_properties(XER_Video_Smoke PROPERTIES LABELS "video;headless")
endif()
if(TEST XER_VideoEditor_Tests)
    set_tests_properties(XER_VideoEditor_Tests PROPERTIES LABELS "editor;headless")
endif()

add_subdirectory(../examples/decode_frame decode_frame)

if(WIN32 AND TARGET EngineScanVST3)
    target_compile_definitions(EngineScanVST3 PRIVATE XER_SCANNER_SELFTEST=1)
    add_test(NAME XER_Scanner_Isolation COMMAND EngineScanVST3 --test-isolation)
    set_tests_properties(XER_Scanner_Isolation PROPERTIES TIMEOUT 25 LABELS "headless;vst3")
endif()
