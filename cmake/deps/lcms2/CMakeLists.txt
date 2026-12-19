# lcms2 overlay port — upstream is autotools-only; compile the flat src/*.c
# translation units into the static archive and emit the pkg-config file
# ffmpeg's require_pkg_config probe consumes.
cmake_minimum_required(VERSION 3.20)
project(lcms2 VERSION 2.17 LANGUAGES C)

file(GLOB LCMS2_SRCS "src/*.c")
add_library(lcms2 STATIC ${LCMS2_SRCS})
target_include_directories(lcms2 PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
set_target_properties(lcms2 PROPERTIES OUTPUT_NAME lcms2)

install(TARGETS lcms2 ARCHIVE DESTINATION lib)
install(FILES include/lcms2.h include/lcms2_plugin.h DESTINATION include)

set(_pc "${CMAKE_CURRENT_BINARY_DIR}/lcms2.pc")
file(WRITE "${_pc}"
"prefix=${CMAKE_INSTALL_PREFIX}
libdir=\${prefix}/lib
includedir=\${prefix}/include

Name: lcms2
Description: Little CMS 2 color engine
Version: ${PROJECT_VERSION}

Libs: -L\${libdir} -llcms2
Cflags: -I\${includedir}
")
install(FILES "${_pc}" DESTINATION lib/pkgconfig)
