cmake_minimum_required(VERSION 3.20)
project(pthreadpool C)

find_path(FXDIV_INCLUDE_DIR fxdiv.h
    PATHS "${XER_DEPS_PREFIX}/include"
    NO_DEFAULT_PATH REQUIRED)

add_library(pthreadpool STATIC
    src/portable-api.c src/pthreads.c src/memory.c)
target_include_directories(pthreadpool
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src ${FXDIV_INCLUDE_DIR})
target_compile_definitions(pthreadpool PRIVATE FXDIV_USE_INLINE_ASSEMBLY=0)
set_target_properties(pthreadpool PROPERTIES POSITION_INDEPENDENT_CODE ON)

install(TARGETS pthreadpool ARCHIVE DESTINATION lib)
install(DIRECTORY include/ DESTINATION include)
