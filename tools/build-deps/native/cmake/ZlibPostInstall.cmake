# Remove accidental shared zlib artifacts and provide pkg-config metadata for
# autotools/FFmpeg consumers. zlib's CMake port does not install zlib.pc.
if(NOT PREFIX)
    message(FATAL_ERROR "ZlibPostInstall: PREFIX is required")
endif()
file(GLOB _shared "${PREFIX}/lib/libz.so*")
foreach(_f IN LISTS _shared)
    file(REMOVE "${_f}")
endforeach()
set(_zconf "${PREFIX}/include/zconf.h")
if(EXISTS "${_zconf}")
    file(READ "${_zconf}" _content)
    string(REPLACE "#if HAVE_UNISTD_H" "#if defined(HAVE_UNISTD_H) || defined(Z_HAVE_UNISTD_H)" _content "${_content}")
    file(WRITE "${_zconf}" "${_content}")
endif()
file(MAKE_DIRECTORY "${PREFIX}/lib/pkgconfig")
file(WRITE "${PREFIX}/lib/pkgconfig/zlib.pc"
"prefix=${PREFIX}
exec_prefix=\${prefix}
libdir=\${prefix}/lib
includedir=\${prefix}/include

Name: zlib
Description: zlib compression library
Version: 1.3.1
Libs: -L\${libdir} -lz
Cflags: -I\${includedir}
")
