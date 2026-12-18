# Configure ICU for one Android ABI. CROSS_BUILD must point at a completed
# host ICU build directory; ICU uses its pkgdata/genrb tools during the cross
# build.
foreach(required SOURCE_DIR BINARY_DIR CROSS_BUILD LLVM_BIN COMPILER_TRIPLE HOST_TRIPLE API)
    if(NOT ${required})
        message(FATAL_ERROR "ConfigureIcuAndroid: ${required} is required")
    endif()
endforeach()
file(MAKE_DIRECTORY "${BINARY_DIR}")
if(EXISTS "${BINARY_DIR}/config.status")
    message(STATUS "ConfigureIcuAndroid: already configured")
    return()
endif()
set(_configure "${SOURCE_DIR}/icu/source/configure")
if(NOT EXISTS "${_configure}")
    set(_configure "${SOURCE_DIR}/source/configure")
endif()
if(NOT EXISTS "${_configure}")
    message(FATAL_ERROR "ConfigureIcuAndroid: configure not found under ${SOURCE_DIR}")
endif()
set(_cc "${LLVM_BIN}/${COMPILER_TRIPLE}${API}-clang")
set(_cxx "${LLVM_BIN}/${COMPILER_TRIPLE}${API}-clang++")
foreach(tool IN ITEMS "${_cc}" "${_cxx}" "${LLVM_BIN}/llvm-ar" "${LLVM_BIN}/llvm-ranlib")
    if(NOT EXISTS "${tool}")
        message(FATAL_ERROR "ConfigureIcuAndroid: missing NDK tool ${tool}")
    endif()
endforeach()
execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env
        "CC=${_cc}" "CXX=${_cxx}"
        "AR=${LLVM_BIN}/llvm-ar" "RANLIB=${LLVM_BIN}/llvm-ranlib"
        "CFLAGS=-O2 -fPIC" "CXXFLAGS=-O2 -fPIC -std=c++17"
        sh "${_configure}"
        "--host=${HOST_TRIPLE}"
        "--prefix=${PREFIX}"
        "--with-cross-build=${CROSS_BUILD}"
        --enable-static --disable-shared
        --disable-tests --disable-samples --disable-extras
        --disable-dyload --with-data-packaging=static
    WORKING_DIRECTORY "${BINARY_DIR}"
    RESULT_VARIABLE _rc
)
if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "ConfigureIcuAndroid: configure failed (${_rc})")
endif()
