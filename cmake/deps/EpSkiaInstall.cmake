# EpSkiaInstall.cmake — install skia archives + headers into the prefix.
#
#   cmake -DSKIA_SRC=<checkout> -DOUT=<out dir> -DPREFIX=<prefix>
#         -P EpSkiaInstall.cmake
#
# Two header layouts (historical dual export):
#   prefix/include/<...>          — flat:      core/SkCanvas.h
#   prefix/include/include/<...>  — repo-rel:  include/core/SkCanvas.h
# plus modules/ under include/modules/ (skottie/svg live there in-tree).

if(NOT SKIA_SRC OR NOT OUT OR NOT PREFIX)
    message(FATAL_ERROR "EpSkiaInstall: SKIA_SRC/OUT/PREFIX required")
endif()

file(MAKE_DIRECTORY "${PREFIX}/include")

# headers: flat layout first
file(GLOB_RECURSE _headers RELATIVE "${SKIA_SRC}/include"
     "${SKIA_SRC}/include/*.h")
foreach(h IN LISTS _headers)
    get_filename_component(_dir "${h}" DIRECTORY)
    file(INSTALL "${SKIA_SRC}/include/${h}"
         DESTINATION "${PREFIX}/include/${_dir}")
    file(INSTALL "${SKIA_SRC}/include/${h}"
         DESTINATION "${PREFIX}/include/include/${_dir}")
endforeach()

# modules/ headers (skottie, svg, skcms, ...)
file(GLOB_RECURSE _mod_headers RELATIVE "${SKIA_SRC}"
     "${SKIA_SRC}/modules/*.h")
foreach(h IN LISTS _mod_headers)
    get_filename_component(_dir "${h}" DIRECTORY)
    file(INSTALL "${SKIA_SRC}/${h}"
         DESTINATION "${PREFIX}/include/${_dir}")
endforeach()

# archives: merge the skia.lib core + produced satellite archives.
file(GLOB _libs "${OUT}/skia.lib" "${OUT}/libskia.a" "${OUT}/obj/skia.lib"
     "${OUT}/obj/libskia.a")
list(GET _libs 0 _core)
if(NOT EXISTS "${_core}")
    message(FATAL_ERROR "EpSkiaInstall: skia archive not found in ${OUT}")
endif()
file(INSTALL "${_core}" DESTINATION "${PREFIX}/lib" RENAME "skia.lib")

# satellite archives consumers may still reference directly
file(GLOB _sats "${OUT}/lib*.a" "${OUT}/*.lib")
foreach(l IN LISTS _sats)
    get_filename_component(_n "${l}" NAME)
    if(NOT _n STREQUAL "skia.lib" AND NOT _n STREQUAL "libskia.a")
        file(INSTALL "${l}" DESTINATION "${PREFIX}/lib")
    endif()
endforeach()

message(STATUS "EpSkiaInstall: skia -> ${PREFIX}")
