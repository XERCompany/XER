cmake_minimum_required(VERSION 3.20)
project(quirc C)
# quirc ships a plain makefile upstream; overlay builds the four library
# translation units as a static archive.
add_library(quirc STATIC
    lib/decode.c
    lib/identify.c
    lib/quirc.c
    lib/version_db.c
)
target_include_directories(quirc PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/lib")
install(TARGETS quirc ARCHIVE DESTINATION lib LIBRARY DESTINATION lib)
install(FILES lib/quirc.h DESTINATION include)
