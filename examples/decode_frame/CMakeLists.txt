# Include this directory from a configured XER build, or point
# XER_SOURCE_DIR at the checkout from a standalone consumer.
cmake_minimum_required(VERSION 3.21)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(DecodeFrame LANGUAGES C CXX)
    if(NOT XER_SOURCE_DIR)
        message(FATAL_ERROR "Set XER_SOURCE_DIR to the XER checkout")
    endif()
    set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
    add_subdirectory("${XER_SOURCE_DIR}" xer EXCLUDE_FROM_ALL)
endif()
add_executable(XER_DecodeFrame main.cc)
target_compile_features(XER_DecodeFrame PRIVATE cxx_std_23)
target_link_libraries(XER_DecodeFrame PRIVATE XER_FFmpeg)
