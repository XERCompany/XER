# Standalone desktop applications share the runtime's widget tree, CSS,
# event routing and renderers. Keep the editor and remote renderer optional.
function(xer_add_desktop_widgets)
    if(TARGET XER_UI_Core)
        return()
    endif()
    set(ui "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
    file(GLOB css CONFIGURE_DEPENDS "${ui}/../content/css/*.cc")
    set(components
        core/ui_events layout/flex motion/accel motion/motion
        style/style_values style/widget_style_host theme/theme
        widgets/badge widgets/button widgets/card widgets/context_menu
        widgets/anime_girl widgets/label widgets/select widgets/separator widgets/stat_card
        widgets/tooltip widgets/widget widgets/widget_tree)
    if(WIN32)
        list(APPEND components
            ../helper/string_win core/application core/window
            platform/windows/input_translator rendering/renderer_provider
            rendering/vulkan/vulkan_renderer rendering/windows/d2d_presenter
            rendering/windows/direct2d_engine rendering/windows/direct2d_renderer
            rendering/windows/raster_util rendering/windows/software_renderer
            theme/theme_loader)
    endif()
    list(TRANSFORM components PREPEND "${ui}/")
    list(TRANSFORM components APPEND ".cc")
    add_library(XER_UI_Core STATIC ${components} ${css})
    target_compile_features(XER_UI_Core PUBLIC cxx_std_23)
    target_compile_definitions(XER_UI_Core PRIVATE XER_UI_STANDALONE)
    target_include_directories(XER_UI_Core PUBLIC "${ui}" "${ui}/..")
    if(WIN32)
        target_compile_definitions(XER_UI_Core PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
        target_link_libraries(XER_UI_Core PUBLIC user32 gdi32 ole32 comdlg32 comctl32
            shell32 dwmapi d2d1 d3d11 d3d12 dxgi dwrite windowscodecs gdiplus)
    endif()
    if(MSVC)
        target_compile_options(XER_UI_Core PRIVATE /utf-8)
    endif()
endfunction()
