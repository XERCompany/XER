# libyuv — SIMD YUV<->RGB conversion (chromium libyuv).
cmake_minimum_required(VERSION 3.21)
project(libyuv CXX)

file(GLOB _yuv_srcs "${CMAKE_CURRENT_SOURCE_DIR}/source/*.cc")
add_library(yuv STATIC ${_yuv_srcs})
target_include_directories(yuv PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)
# the *_win.cc / *_gcc.cc / *_neon.cc units self-guard by arch macros —
# keep the toolchain warnings quiet; SSE paths dispatch at runtime.
target_compile_options(yuv PRIVATE /w)

install(TARGETS yuv ARCHIVE DESTINATION lib)
install(DIRECTORY include/ DESTINATION include)
