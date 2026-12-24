cmake_minimum_required(VERSION 3.21)

# MVE tests ride the unified editor build (tests/ -> mve) and can also
# configure standalone for a CPU-only fast lane without the multimedia
# dependencies. Both modes compile the same suite into the same targets;
# standalone only differs in how XER_AIFindObject/XER_ContentMve arrive.
set(XER_MVE_STANDALONE OFF)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(XER_MVE_STANDALONE ON)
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

if(NOT DEFINED XER_ROOT)
    get_filename_component(XER_ROOT "../.." ABSOLUTE)
endif()

# Unified tree: onnxruntime arrives through src/content/ai ahead of tests/.
# Auto-enable the ORT suite when the runtime import target exists; any missing
# piece degrades to a skipped suite with a status line instead of breaking the
# editor build. Standalone keeps the explicit opt-in and strict REQUIRED.
if(NOT XER_MVE_STANDALONE AND NOT DEFINED XER_MVE_TEST_ORT)
    set(XER_MVE_TEST_ORT ON)
endif()
if(XER_MVE_TEST_ORT AND NOT TARGET onnxruntime::onnxruntime)
    if(XER_MVE_STANDALONE)
        # Standalone already found the package above when the option is ON.
    else()
        find_package(onnxruntime CONFIG QUIET HINTS "${XER_ROOT}/third_party/prefix")
    endif()
endif()
set(XER_MVE_ORT_READY OFF)
if(XER_MVE_TEST_ORT)
    if(TARGET onnxruntime::onnxruntime OR TARGET onnxruntime)
        find_package(Python3 COMPONENTS Interpreter QUIET)
        if(Python3_Interpreter_FOUND)
            set(XER_MVE_ORT_READY ON)
        elseif(XER_MVE_STANDALONE)
            find_package(Python3 REQUIRED COMPONENTS Interpreter)
        else()
            message(STATUS "MVE ORT suite skipped: Python3 interpreter not found")
        endif()
    else()
        if(NOT XER_MVE_STANDALONE)
            message(STATUS "MVE ORT suite skipped: onnxruntime not available")
        endif()
    endif()
endif()

add_executable(XER_Mve_Smoke mve_smoke.cc)
target_link_libraries(XER_Mve_Smoke PRIVATE XER_ContentMve)
add_test(NAME XER_Mve_Smoke COMMAND XER_Mve_Smoke)

add_executable(XER_Mve_DataMatrix mve_datamatrix_test.cc)
target_link_libraries(XER_Mve_DataMatrix PRIVATE XER_ContentMve)
add_test(NAME XER_Mve_DataMatrix COMMAND XER_Mve_DataMatrix)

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

add_executable(XER_Mve_Video mve_video_test.cc)
target_link_libraries(XER_Mve_Video PRIVATE XER_ContentMve)
mve_link_images(XER_Mve_Video)
if(TARGET XER_Video)
    target_link_libraries(XER_Mve_Video PRIVATE XER_Video)
else()
    target_sources(XER_Mve_Video PRIVATE "${XER_ROOT}/src/video/frame.cc")
endif()
add_test(NAME XER_Mve_Video COMMAND XER_Mve_Video)

if(XER_MVE_HAS_GALLERY)
    add_executable(XER_Mve_Gallery mve_gallery_test.cc)
    target_link_libraries(XER_Mve_Gallery PRIVATE XER_ContentMve)
    add_test(NAME XER_Mve_Gallery COMMAND XER_Mve_Gallery)
endif()

if(XER_MVE_ORT_READY)
    set(XER_MVE_REQUIRE_PROVIDER "" CACHE STRING "Require CUDA or DirectML without CPU fallback")
    add_executable(XER_Mve_Ort mve_onnx.cc)
    target_link_libraries(XER_Mve_Ort PRIVATE XER_ContentMve)
    mve_link_images(XER_Mve_Ort)
    if(WIN32 AND XER_ORT_RUNTIME_DLLS)
        foreach(target XER_Mve_Smoke XER_Mve_Video XER_Mve_Ort XER_Mve_Gallery)
            if(NOT TARGET ${target})
                continue()
            endif()
            add_custom_command(TARGET ${target} POST_BUILD
                COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${XER_ORT_RUNTIME_DLLS}
                        "$<TARGET_FILE_DIR:${target}>" VERBATIM)
        endforeach()
    endif()
    add_test(NAME XER_Mve_Ort COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/onnx_fixtures.py"
             "$<TARGET_FILE:XER_Mve_Ort>" ${XER_MVE_REQUIRE_PROVIDER})
endif()

# Desktop monitor + AI Security panel: previously standalone-only, now part of
# the unified build whenever the widget core and ORT suite are present.
if(XER_MVE_ORT_READY AND WIN32)
    include("${XER_ROOT}/src/ui/desktop_widgets.cmake")
    xer_add_desktop_widgets()
    set(_monitor "${XER_ROOT}/tools/AI_Security")
    add_executable(XER_Monitor_UI monitor_ui.cc "${_monitor}/dashboard.cc")
    target_include_directories(XER_Monitor_UI PRIVATE "${_monitor}")
    target_link_libraries(XER_Monitor_UI PRIVATE XER_UI_Core)
    add_test(NAME XER_Monitor_UI COMMAND XER_Monitor_UI)
    if(NOT TARGET AI_Security)
        add_subdirectory("${XER_ROOT}/tools/AI_Security" security)
    endif()
endif()
