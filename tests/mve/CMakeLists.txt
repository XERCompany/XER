cmake_minimum_required(VERSION 3.21)

# Run the CPU suite without provisioning the editor's multimedia dependencies.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(XER_MveTests LANGUAGES C CXX)
    enable_testing()
    get_filename_component(XER_ROOT "../.." ABSOLUTE)
    include("${XER_ROOT}/cmake/config_checks.cmake")
    add_library(XER_AIFindObject STATIC "${XER_ROOT}/src/content/ai/onnx_session/onnx_session.cc")
    target_compile_features(XER_AIFindObject PUBLIC cxx_std_23)
    option(XER_MVE_TEST_ORT "Exercise ONNX Runtime and provider selection" OFF)
    if(XER_MVE_TEST_ORT)
        find_package(onnxruntime CONFIG REQUIRED HINTS "${XER_ROOT}/third_party/prefix")
        target_link_libraries(XER_AIFindObject PRIVATE onnxruntime::onnxruntime)
        target_compile_definitions(XER_AIFindObject PRIVATE XER_AI_ONNX_ONNXRUNTIME=1)
    endif()
    add_subdirectory("${XER_ROOT}/src/content/mve" mve)
endif()

add_executable(XER_Mve_Smoke mve_smoke.cc)
target_link_libraries(XER_Mve_Smoke PRIVATE XER_ContentMve)
add_test(NAME XER_Mve_Smoke COMMAND XER_Mve_Smoke)

function(mve_link_images target)
    if(TARGET XER_Image)
        target_link_libraries(${target} PRIVATE XER_Image)
    else()
        target_sources(${target} PRIVATE
            "${XER_ROOT}/src/image/core/image_buffer.cc"
            "${XER_ROOT}/src/image/core/color_space.cc"
            "${XER_ROOT}/src/image/core/pixel_format.cc")
    endif()
endfunction()
mve_link_images(XER_Mve_Smoke)

if(XER_MVE_TEST_ORT)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(XER_MVE_REQUIRE_PROVIDER "" CACHE STRING "Require CUDA or DirectML without CPU fallback")
    add_executable(XER_Mve_Ort mve_onnx.cc)
    target_link_libraries(XER_Mve_Ort PRIVATE XER_ContentMve)
    mve_link_images(XER_Mve_Ort)
    if(WIN32 AND XER_ORT_RUNTIME_DLLS)
        foreach(target XER_Mve_Smoke XER_Mve_Ort)
            add_custom_command(TARGET ${target} POST_BUILD
                COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${XER_ORT_RUNTIME_DLLS}
                        "$<TARGET_FILE_DIR:${target}>" VERBATIM)
        endforeach()
    endif()
    add_test(NAME XER_Mve_Ort COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/onnx_fixtures.py"
             "$<TARGET_FILE:XER_Mve_Ort>" ${XER_MVE_REQUIRE_PROVIDER})
endif()

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR AND XER_MVE_TEST_ORT)
    include("${XER_ROOT}/src/ui/desktop_widgets.cmake")
    xer_add_desktop_widgets()
    set(_monitor "${XER_ROOT}/tools/AI_Security")
    add_executable(XER_Monitor_UI monitor_ui.cc "${_monitor}/dashboard.cc")
    target_include_directories(XER_Monitor_UI PRIVATE "${_monitor}")
    target_link_libraries(XER_Monitor_UI PRIVATE XER_UI_Core)
    add_test(NAME XER_Monitor_UI COMMAND XER_Monitor_UI)
    add_subdirectory("${XER_ROOT}/tools/AI_Security" security)
endif()
