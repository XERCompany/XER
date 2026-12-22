# Desktop monitor. The standalone MVE build compiles the same XER UI
# backends without pulling in the editor, codec or plugin dependencies.
if(NOT WIN32)
    return()
endif()

get_filename_component(_src "../../src" ABSOLUTE)
add_executable(AI_Security WIN32 main.cc dashboard.cc dashboard.h)
set_target_properties(AI_Security PROPERTIES OUTPUT_NAME "AI Security")
target_compile_features(AI_Security PRIVATE cxx_std_23)
target_compile_definitions(AI_Security PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
target_include_directories(AI_Security PRIVATE "${_src}" "${_src}/ui")
target_link_libraries(AI_Security PRIVATE XER_ContentMve user32 gdi32 ole32 comdlg32
    dwmapi d2d1 d3d11 dxgi dwrite windowscodecs)
if(MINGW)
    target_link_options(AI_Security PRIVATE -municode)
endif()

if(TARGET XER_UI_Core)
    target_link_libraries(AI_Security PRIVATE XER_UI_Core XER_AsyncIO XER_Helper XER_Image)
else()
    target_compile_definitions(AI_Security PRIVATE XER_UI_STANDALONE)
    target_sources(AI_Security PRIVATE
        "${_src}/helper/string_win.cc"
        "${_src}/ui/theme/theme.cc"
        "${_src}/ui/rendering/windows/direct2d_renderer.cc"
        "${_src}/ui/rendering/windows/raster_util.cc"
        "${_src}/ui/rendering/windows/software_renderer.cc")
    mve_link_images(AI_Security)
    if(XER_ORT_RUNTIME_DLLS)
        add_custom_command(TARGET AI_Security POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${XER_ORT_RUNTIME_DLLS}
                    "$<TARGET_FILE_DIR:AI_Security>" VERBATIM)
    endif()
    add_test(NAME AI_Security_Preview COMMAND AI_Security --self-test)
    set_tests_properties(AI_Security_Preview PROPERTIES TIMEOUT 45)
endif()
