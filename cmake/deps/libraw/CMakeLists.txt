cmake_minimum_required(VERSION 3.20)
# Hand-written cmake build for LibRaw (static) — upstream ships autotools/
# qmake/vcxproj but no cmake.
project(libraw CXX C)

set(SRC ${CMAKE_CURRENT_SOURCE_DIR})
file(GLOB libraw_srcs
    ${SRC}/src/*.cpp
    ${SRC}/src/decoders/*.cpp
    ${SRC}/src/demosaic/*.cpp
    ${SRC}/src/integration/*.cpp
    ${SRC}/src/metadata/*.cpp
    ${SRC}/src/postprocessing/*.cpp
    ${SRC}/src/utils/*.cpp
    ${SRC}/src/tables/*.cpp
    ${SRC}/src/write/*.cpp
    ${SRC}/src/x3f/*.cpp)
add_library(raw STATIC ${libraw_srcs})
target_include_directories(raw PUBLIC ${SRC} PRIVATE ${SRC}/internal ${SRC}/src)
target_compile_definitions(raw PRIVATE _CRT_SECURE_NO_WARNINGS WIN32 LIBRAW_NODLL)
target_compile_definitions(raw PUBLIC LIBRAW_NODLL)
set_target_properties(raw PROPERTIES CXX_STANDARD 17 OUTPUT_NAME raw)

install(TARGETS raw ARCHIVE DESTINATION lib)
install(DIRECTORY ${SRC}/libraw DESTINATION include)
