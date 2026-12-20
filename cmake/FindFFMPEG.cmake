# FindFFMPEG.cmake — locate the build-deps FFmpeg inside XER_DEPS_PREFIX.
#
# FFmpeg installs only pkg-config files (libavcodec.pc, ...) into
# prefix/lib/pkgconfig; deps_prefix.cmake already pins PKG_CONFIG_LIBDIR
# there, so pkg_check_modules sees exactly the superbuild artifacts.
#
# Exported variables (consumed bare by several targets):
#   FFMPEG_FOUND
#   FFMPEG_INCLUDE_DIRS
#   FFMPEG_LIBRARY_DIRS
#   FFMPEG_LIBRARIES        — full static closure (Libs.private resolved)
#
# Also exports PkgConfig::FFMPEG as a fallback imported target.

find_package(PkgConfig QUIET)

if(PKG_CONFIG_FOUND)
    pkg_check_modules(PC_FFMPEG QUIET
        libavdevice libavfilter libavformat libavcodec
        libswresample libswscale libavutil libavxersocket)
endif()

set(FFMPEG_INCLUDE_DIRS ${PC_FFMPEG_STATIC_INCLUDE_DIRS})
set(FFMPEG_LIBRARY_DIRS ${PC_FFMPEG_STATIC_LIBRARY_DIRS})
set(FFMPEG_LDFLAGS ${PC_FFMPEG_STATIC_LDFLAGS})
set(FFMPEG_VERSION ${PC_FFMPEG_VERSION})

# pkg-config on Windows returns a mixed bag: -l names, bare .lib files,
# -L dirs and MSVC-style -libpath: entries baked in by configure. Our
# archives are named lib*.a (Unix style) which MSVC find_library rules
# never match, so resolve every token into an absolute path ourselves.
set(_ffmpeg_dirs ${PC_FFMPEG_STATIC_LIBRARY_DIRS} ${PC_FFMPEG_LIBRARY_DIRS})
set(_ffmpeg_names "")
set(FFMPEG_LIBRARIES "")
foreach(_item IN LISTS PC_FFMPEG_STATIC_LDFLAGS PC_FFMPEG_LDFLAGS)
    if(_item MATCHES "^-libpath:(.+)$" OR _item MATCHES "^/LIBPATH:(.+)$")
        list(APPEND _ffmpeg_dirs "${CMAKE_MATCH_1}")
    elseif(_item MATCHES "^-L(.+)$")
        list(APPEND _ffmpeg_dirs "${CMAKE_MATCH_1}")
    elseif(_item MATCHES "^-l(.+)$")
        list(APPEND _ffmpeg_names "${CMAKE_MATCH_1}")
    elseif(_item MATCHES "\\.(lib|a)$")
        if(IS_ABSOLUTE "${_item}")
            list(APPEND FFMPEG_LIBRARIES "${_item}")
        else()
            list(APPEND _ffmpeg_names "${_item}")
        endif()
    endif()
endforeach()
list(REMOVE_DUPLICATES _ffmpeg_dirs)
foreach(_name IN LISTS _ffmpeg_names)
    string(REGEX REPLACE "\\.(lib|a)$" "" _base "${_name}")
    string(REGEX REPLACE "^lib" "" _nolib "${_base}")
    set(_found "")
    foreach(_dir IN LISTS _ffmpeg_dirs)
        foreach(_cand "lib${_base}.a" "lib${_base}.lib" "lib${_nolib}.a" "${_base}.lib")
            if(NOT _found AND EXISTS "${_dir}/${_cand}")
                set(_found "${_dir}/${_cand}")
            endif()
        endforeach()
    endforeach()
    if(_found)
        list(APPEND FFMPEG_LIBRARIES "${_found}")
    elseif(NOT _name STREQUAL "m")
        # System archive (kernel32.lib, ...) — lld-link resolves it from
        # the sysroot libpath. "m" has no Windows import lib; math is in
        # the CRT, so it is skipped outright.
        list(APPEND FFMPEG_LIBRARIES "${_name}")
    endif()
endforeach()
# Static ffmpeg drags in Win32 system import libs that configure's own
# probes linked but never recorded in the .pc files (schannel's
# secur32 is the visible one). They resolve bare from the sysroot.
if(WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Windows")
    list(APPEND FFMPEG_LIBRARIES secur32.lib)
endif()
list(REMOVE_DUPLICATES FFMPEG_LIBRARIES)

if(PC_FFMPEG_FOUND AND NOT TARGET PkgConfig::FFMPEG)
    add_library(PkgConfig::FFMPEG INTERFACE IMPORTED)
    set_target_properties(PkgConfig::FFMPEG PROPERTIES
        INTERFACE_INCLUDE_DIRECTORIES "${FFMPEG_INCLUDE_DIRS}"
        INTERFACE_LINK_LIBRARIES "${FFMPEG_LIBRARIES}")
endif()

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(FFMPEG
    REQUIRED_VARS FFMPEG_LIBRARIES FFMPEG_INCLUDE_DIRS
    VERSION_VAR FFMPEG_VERSION)

mark_as_advanced(FFMPEG_INCLUDE_DIRS FFMPEG_LIBRARY_DIRS FFMPEG_LIBRARIES)
