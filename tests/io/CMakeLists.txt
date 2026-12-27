cmake_minimum_required(VERSION 3.21)
project(XER_IO_Check LANGUAGES CXX)
enable_testing()
find_package(Threads REQUIRED)
add_executable(XER_IO_Check
    ../async_io_regression.cc
    ../../src/helper/tool_to.cc
    ../../src/async_io/io_thread_pool.cc
    ../../src/async_io/async_file_reader.cc
    ../../src/async_io/async_file_writer.cc
    ../../src/media/demuxer/async_data_source.cc
    ../../src/media/demuxer/file_data_source.cc)
target_compile_features(XER_IO_Check PRIVATE cxx_std_23)
target_compile_definitions(XER_IO_Check PRIVATE XER_IO_STANDALONE=1)
target_include_directories(XER_IO_Check PRIVATE ../../src ../../tools/video_editor)
target_link_libraries(XER_IO_Check PRIVATE Threads::Threads)
set(XER_SANITIZER "" CACHE STRING "address or thread")
if(XER_SANITIZER)
    if(NOT XER_SANITIZER MATCHES "^(address|thread)$" OR NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
        message(FATAL_ERROR "Use address or thread on Linux")
    endif()
    target_compile_options(XER_IO_Check PRIVATE -g -O1 -fno-omit-frame-pointer -fsanitize=${XER_SANITIZER})
    target_link_options(XER_IO_Check PRIVATE -fsanitize=${XER_SANITIZER})
endif()
add_test(NAME XER_IO_Check COMMAND XER_IO_Check)
set_tests_properties(XER_IO_Check PROPERTIES LABELS "headless;fast" TIMEOUT 60
    ENVIRONMENT "ENGINE_ASYNC_IO_WORKERS=2")
