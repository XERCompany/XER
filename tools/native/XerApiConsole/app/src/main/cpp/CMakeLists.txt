cmake_minimum_required(VERSION 3.22.1)
project(audioconverter_native LANGUAGES CXX)

get_filename_component(XER_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../../../../../.." ABSOLUTE)

if(NOT TARGET xer_android_sdk)
    add_subdirectory(${XER_ROOT}/src/jni xer_android_sdk)
endif()

add_library(xer_native_app SHARED
    native_bridge.cpp
    ${XER_ROOT}/src/jni/xer_jni_api.cc
    ${XER_ROOT}/src/jni/xer_extended_api.cc
)

target_compile_features(xer_native_app PRIVATE cxx_std_23)
target_include_directories(xer_native_app PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${XER_ROOT}/src
    ${XER_ROOT}/src/jni
)
target_link_options(xer_native_app PRIVATE
    "-Wl,--version-script=${XER_ROOT}/src/jni/xer_android_exports.map"
)

target_link_libraries(xer_native_app PRIVATE
    xer_android_sdk
    aaudio
    android
    log
)
