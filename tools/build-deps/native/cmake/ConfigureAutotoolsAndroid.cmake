# Small autotools cross-configure helper for Android native dependencies.
foreach(required SOURCE_DIR BINARY_DIR LLVM_BIN COMPILER_TRIPLE HOST_TRIPLE API EXTRA_ARGS)
    if(NOT DEFINED ${required})
        message(FATAL_ERROR "ConfigureAutotoolsAndroid: ${required} is required")
    endif()
endforeach()
if(EXISTS "${BINARY_DIR}/config.status")
    message(STATUS "ConfigureAutotoolsAndroid: already configured")
    return()
endif()
set(_configure "${SOURCE_DIR}/configure")
if(NOT EXISTS "${_configure}")
    message(FATAL_ERROR "ConfigureAutotoolsAndroid: configure not found at ${_configure}")
endif()
set(_cc "${LLVM_BIN}/${COMPILER_TRIPLE}${API}-clang")
set(_cxx "${LLVM_BIN}/${COMPILER_TRIPLE}${API}-clang++")
foreach(tool IN ITEMS "${_cc}" "${_cxx}" "${LLVM_BIN}/llvm-ar" "${LLVM_BIN}/llvm-ranlib")
    if(NOT EXISTS "${tool}")
        message(FATAL_ERROR "ConfigureAutotoolsAndroid: missing NDK tool ${tool}")
    endif()
endforeach()
separate_arguments(_extra UNIX_COMMAND "${EXTRA_ARGS}")
execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env
        "CC=${_cc}" "CXX=${_cxx}"
        "AR=${LLVM_BIN}/llvm-ar" "RANLIB=${LLVM_BIN}/llvm-ranlib"
        "CFLAGS=-O2 -fPIC" "CXXFLAGS=-O2 -fPIC -std=c++17"
        sh "${_configure}"
        "--host=${HOST_TRIPLE}"
        "--prefix=${PREFIX}"
        --enable-static --disable-shared
        ${_extra}
    WORKING_DIRECTORY "${BINARY_DIR}"
    RESULT_VARIABLE _rc
)
if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "ConfigureAutotoolsAndroid: configure failed (${_rc})")
endif()
