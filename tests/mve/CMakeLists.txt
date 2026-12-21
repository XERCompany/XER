cmake_minimum_required(VERSION 3.21)

# Run the CPU suite without provisioning the editor's multimedia dependencies.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(XER_MveTests LANGUAGES C CXX)
    enable_testing()
    get_filename_component(XER_ROOT "../.." ABSOLUTE)
    include("${XER_ROOT}/cmake/config_checks.cmake")
    add_library(XER_AIFindObject STATIC "${XER_ROOT}/src/content/ai/onnx_session/onnx_session.cc")
    target_compile_features(XER_AIFindObject PUBLIC cxx_std_23)
    add_subdirectory("${XER_ROOT}/src/content/mve" mve)
endif()

add_executable(XER_Mve_Smoke mve_smoke.cc)
target_link_libraries(XER_Mve_Smoke PRIVATE XER_ContentMve)
add_test(NAME XER_Mve_Smoke COMMAND XER_Mve_Smoke)

if(TARGET XER_Image)
    target_link_libraries(XER_Mve_Smoke PRIVATE XER_Image)
else()
    target_sources(XER_Mve_Smoke PRIVATE
        "${XER_ROOT}/src/image/core/image_buffer.cc"
        "${XER_ROOT}/src/image/core/color_space.cc"
        "${XER_ROOT}/src/image/core/pixel_format.cc")
endif()
