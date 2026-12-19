cmake_minimum_required(VERSION 3.20)
project(xvidcore VERSION 1.3.7 LANGUAGES C)

file(GLOB_RECURSE XVID_SRCS "${CMAKE_CURRENT_SOURCE_DIR}/xvidcore/src/*.c")
# the architecture asm dirs are nasm/gas only; the portable C fallbacks in the
# parent dirs cover the same entry points.
list(FILTER XVID_SRCS EXCLUDE REGEX "_asm/")
# examples/debug frontend helpers are not part of the core library
list(FILTER XVID_SRCS EXCLUDE REGEX "utils/xvid_bench|examples")
add_library(xvidcore STATIC ${XVID_SRCS})
target_include_directories(xvidcore PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/xvidcore/src" "${CMAKE_INSTALL_PREFIX}/include")
target_compile_definitions(xvidcore PRIVATE _CRT_SECURE_NO_WARNINGS ARCH_IS_64BIT ARCH_IS_GENERIC)
install(TARGETS xvidcore ARCHIVE DESTINATION lib)
install(FILES xvidcore/src/xvid.h DESTINATION include)
