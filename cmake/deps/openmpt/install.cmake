# With OS=Windows_NT the upstream Makefile uses "echo install" and omits
# libopenmpt.pc from OUTPUTS. Stage the static MSVC build explicitly.
cmake_minimum_required(VERSION 3.21)
if(NOT SOURCE_DIR OR NOT PREFIX_DIR OR NOT OPENMPT_VERSION)
    message(FATAL_ERROR "SOURCE_DIR, PREFIX_DIR and OPENMPT_VERSION are required")
endif()

file(MAKE_DIRECTORY "${PREFIX_DIR}/lib/pkgconfig")
file(COPY_FILE "${SOURCE_DIR}/bin/libopenmpt.a" "${PREFIX_DIR}/lib/openmpt.lib"
     ONLY_IF_DIFFERENT)
set(api "${SOURCE_DIR}/libopenmpt")
file(GLOB callbacks "${api}/libopenmpt_stream_callbacks_*.h")
file(COPY "${api}/libopenmpt.h" "${api}/libopenmpt.hpp"
          "${api}/libopenmpt_config.h" "${api}/libopenmpt_version.h"
          "${api}/libopenmpt_ext.h" "${api}/libopenmpt_ext.hpp" ${callbacks}
     DESTINATION "${PREFIX_DIR}/include/libopenmpt")
file(COPY "${SOURCE_DIR}/LICENSE" DESTINATION "${PREFIX_DIR}/share/doc/libopenmpt")

# config-mingw-w64.mk uses bundled codecs and links these Windows libraries.
set(prefix "${PREFIX_DIR}")
set(exec_prefix "\${prefix}")
set(libdir "\${prefix}/lib")
set(includedir "\${prefix}/include")
set(VERSION "${OPENMPT_VERSION}")
set(LIBOPENMPT_REQUIRES_PRIVATE "")
set(LIBOPENMPT_LIBS_PRIVATE "-lole32 -lrpcrt4")
configure_file("${api}/libopenmpt.pc.in"
               "${PREFIX_DIR}/lib/pkgconfig/libopenmpt.pc" @ONLY)
