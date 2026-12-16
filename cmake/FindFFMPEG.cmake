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
        libswresample libswscale libavutil)
endif()

set(FFMPEG_INCLUDE_DIRS ${PC_FFMPEG_STATIC_INCLUDE_DIRS})
set(FFMPEG_LIBRARY_DIRS ${PC_FFMPEG_STATIC_LIBRARY_DIRS})
set(FFMPEG_LIBRARIES ${PC_FFMPEG_STATIC_LINK_LIBRARIES})
set(FFMPEG_LDFLAGS ${PC_FFMPEG_STATIC_LDFLAGS})
set(FFMPEG_VERSION ${PC_FFMPEG_VERSION})

if(NOT FFMPEG_LIBRARIES)
    set(FFMPEG_LIBRARIES ${PC_FFMPEG_STATIC_LIBRARIES})
endif()
if(NOT FFMPEG_LIBRARIES AND PC_FFMPEG_LIBRARIES)
    set(FFMPEG_INCLUDE_DIRS ${PC_FFMPEG_INCLUDE_DIRS})
    set(FFMPEG_LIBRARY_DIRS ${PC_FFMPEG_LIBRARY_DIRS})
    set(FFMPEG_LIBRARIES ${PC_FFMPEG_LIBRARIES})
    set(FFMPEG_LDFLAGS ${PC_FFMPEG_LDFLAGS})
endif()

if(PC_FFMPEG_FOUND AND NOT TARGET PkgConfig::FFMPEG)
    add_library(PkgConfig::FFMPEG INTERFACE IMPORTED)
    set_target_properties(PkgConfig::FFMPEG PROPERTIES
        INTERFACE_INCLUDE_DIRECTORIES "${FFMPEG_INCLUDE_DIRS}"
        INTERFACE_LINK_DIRECTORIES "${FFMPEG_LIBRARY_DIRS}"
        INTERFACE_LINK_LIBRARIES "${FFMPEG_LIBRARIES}"
        INTERFACE_LINK_OPTIONS "${PC_FFMPEG_STATIC_LDFLAGS_OTHER}")
endif()

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(FFMPEG
    REQUIRED_VARS FFMPEG_LIBRARIES FFMPEG_INCLUDE_DIRS
    VERSION_VAR FFMPEG_VERSION)

mark_as_advanced(FFMPEG_INCLUDE_DIRS FFMPEG_LIBRARY_DIRS FFMPEG_LIBRARIES)
