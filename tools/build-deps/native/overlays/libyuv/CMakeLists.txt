cmake_minimum_required(VERSION 3.21)
project(libyuv CXX)

file(GLOB _yuv_srcs "${CMAKE_CURRENT_SOURCE_DIR}/source/*.cc")
add_library(yuv STATIC ${_yuv_srcs})
target_include_directories(yuv PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)
target_compile_options(yuv PRIVATE -w)
target_compile_definitions(yuv PRIVATE LIBYUV_DISABLE_SME)
set_target_properties(yuv PROPERTIES POSITION_INDEPENDENT_CODE ON)

install(TARGETS yuv ARCHIVE DESTINATION lib)
install(DIRECTORY include/ DESTINATION include)
