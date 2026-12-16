cmake_minimum_required(VERSION 3.20)
# webgpu-headers is a headers-only repo with no build system upstream —
# overlay that just installs webgpu.h into the prefix.
project(webgpu-headers NONE)
install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/webgpu.h DESTINATION include)
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/webgpu_cpp.h)
    install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/webgpu_cpp.h DESTINATION include)
endif()
