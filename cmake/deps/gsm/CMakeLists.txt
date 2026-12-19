cmake_minimum_required(VERSION 3.20)
project(gsm C)
# gsm 1.0.x (quut.com tarball) ships a makefile-only unix build; this
# overlay compiles the same src/*.c set as a static library.
file(GLOB GSM_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/src/*.c")
# toast*.c are the unix command-line frontend (utime.h, unistd) — the library
# proper is the gsm_* + codec units only.
list(FILTER GSM_SOURCES EXCLUDE REGEX "toast")
add_library(gsm STATIC ${GSM_SOURCES})
target_include_directories(gsm PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/inc")
install(TARGETS gsm ARCHIVE DESTINATION lib LIBRARY DESTINATION lib)
# ffmpeg probes both <gsm.h> and <gsm/gsm.h>
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/inc/gsm.h" DESTINATION include)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/inc/gsm.h" DESTINATION include/gsm)
