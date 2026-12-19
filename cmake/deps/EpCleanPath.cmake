# XER_EP_PATH_TAIL — sanitized PATH tail for ExternalProject step
# scripts (-P). The raw $ENV{PATH} can carry literal %VAR% entries
# (REG_EXPAND_SZ values such as "%SystemDrive%\...") which busybox/
# msys tools turn into a literal "%SystemDrive%" directory in the
# working dir. tools/build-deps configure runs xer_up_expand_path
# over PATH once and writes the result to ep/clean_path.txt; this
# helper reads it back. Falls back to the raw environment when the
# file is absent (foreign build dir, pre-bootstrap runs).

# PATH list separator for the host executing the build: ";" on Windows,
# ":" on posix hosts cross-compiling through clang-cl/xwin.
if(CMAKE_HOST_UNIX)
    set(XER_HOST_PATHSEP ":")
else()
    set(XER_HOST_PATHSEP ";")
endif()

set(XER_EP_PATH_TAIL "$ENV{PATH}")
get_filename_component(_xer_clean_path_file
    "${CMAKE_CURRENT_LIST_DIR}/../../third_party/.build-deps/ep/clean_path.txt"
    ABSOLUTE)
if(EXISTS "${_xer_clean_path_file}")
    file(STRINGS "${_xer_clean_path_file}" _xer_clean_path
         LIMIT_COUNT 1 NO_HEX_CONVERSION)
    if(_xer_clean_path)
        set(XER_EP_PATH_TAIL "${_xer_clean_path}")
    endif()
endif()
unset(_xer_clean_path_file)
unset(_xer_clean_path)
