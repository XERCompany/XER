# Configure one host ICU build tree. ICU cross-builds need these host tools
# even when only target libraries are installed.
if(NOT SOURCE_DIR OR NOT BINARY_DIR)
    message(FATAL_ERROR "ConfigureIcuHost: SOURCE_DIR/BINARY_DIR are required")
endif()
if(EXISTS "${BINARY_DIR}/config.status")
    message(STATUS "ConfigureIcuHost: already configured")
    return()
endif()
set(_configure "${SOURCE_DIR}/icu/source/configure")
if(NOT EXISTS "${_configure}")
    set(_configure "${SOURCE_DIR}/source/configure")
endif()
if(NOT EXISTS "${_configure}")
    message(FATAL_ERROR "ConfigureIcuHost: configure not found under ${SOURCE_DIR}")
endif()
execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env
        "CC=cc" "CXX=c++" "CFLAGS=-O2" "CXXFLAGS=-O2 -std=c++17"
        sh "${_configure}"
        --enable-static --disable-shared
        --disable-tests --disable-samples --disable-extras
        --disable-dyload --with-data-packaging=static
    WORKING_DIRECTORY "${BINARY_DIR}"
    RESULT_VARIABLE _rc
)
if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "ConfigureIcuHost: configure failed (${_rc})")
endif()
