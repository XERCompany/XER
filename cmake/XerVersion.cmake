# Canonical XER version shared by CMake, Android Gradle, and release packaging.
# The repository root XER_VERSION.txt file is the single source of truth.
if(NOT XER_VERSION_FILE)
    if(DEFINED XER_CONFIG_ROOT)
        set(XER_VERSION_FILE "${XER_CONFIG_ROOT}/XER_VERSION.txt")
    else()
        set(XER_VERSION_FILE "${CMAKE_SOURCE_DIR}/XER_VERSION.txt")
    endif()
endif()
if(NOT EXISTS "${XER_VERSION_FILE}")
    message(FATAL_ERROR "XER version file not found: ${XER_VERSION_FILE}")
endif()
# XER_VERSION.txt is an input to configure_file(); make incremental Android/desktop
# builds regenerate config.h automatically when it changes.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${XER_VERSION_FILE}")
file(STRINGS "${XER_VERSION_FILE}" XER_VERSION_STRING LIMIT_COUNT 1)
string(STRIP "${XER_VERSION_STRING}" XER_VERSION_STRING)
if(NOT XER_VERSION_STRING MATCHES "^([0-9]+)\\.([0-9]+)\\.([0-9]+)$")
    message(FATAL_ERROR "XER_VERSION.txt must contain MAJOR.MINOR.PATCH, got '${XER_VERSION_STRING}'")
endif()
set(XER_VERSION_MAJOR "${CMAKE_MATCH_1}")
set(XER_VERSION_MINOR "${CMAKE_MATCH_2}")
set(XER_VERSION_PATCH "${CMAKE_MATCH_3}")
foreach(_xer_v IN ITEMS XER_VERSION_MAJOR XER_VERSION_MINOR XER_VERSION_PATCH)
    string(REGEX REPLACE "^0+" "" ${_xer_v} "${${_xer_v}}")
    if(${_xer_v} STREQUAL "")
        set(${_xer_v} 0)
    endif()
endforeach()
math(EXPR XER_VERSION_CODE
    "${XER_VERSION_MAJOR} * 10000 + ${XER_VERSION_MINOR} * 100 + ${XER_VERSION_PATCH}")
set(XER_VERSION_NUMBER "${XER_VERSION_CODE}")

set(XER_BUILD_TAG "" CACHE STRING "Release/build tag embedded into config.h")
if(DEFINED ENV{XER_BUILD_TAG} AND NOT "$ENV{XER_BUILD_TAG}" STREQUAL "")
    # Release workflows update this per tag; do not let an older cached empty
    # value hide the environment supplied for the current configure.
    set(XER_BUILD_TAG "$ENV{XER_BUILD_TAG}")
endif()
if(NOT XER_BUILD_COMMIT)
    if(DEFINED ENV{GITHUB_SHA} AND NOT "$ENV{GITHUB_SHA}" STREQUAL "")
        set(XER_BUILD_COMMIT "$ENV{GITHUB_SHA}")
    else()
        find_package(Git QUIET)
        if(Git_FOUND AND EXISTS "${XER_VERSION_FILE}")
            get_filename_component(_xer_version_dir "${XER_VERSION_FILE}" DIRECTORY)
            execute_process(
                COMMAND "${GIT_EXECUTABLE}" rev-parse --short=12 HEAD
                WORKING_DIRECTORY "${_xer_version_dir}"
                OUTPUT_VARIABLE XER_BUILD_COMMIT
                OUTPUT_STRIP_TRAILING_WHITESPACE
                ERROR_QUIET)
        endif()
    endif()
endif()
if(NOT XER_BUILD_COMMIT)
    set(XER_BUILD_COMMIT "unknown")
endif()
