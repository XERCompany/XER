include(${CMAKE_CURRENT_LIST_DIR}/EpCleanPath.cmake)
# ep_cmake build wrapper: re-export the xwin INCLUDE/LIB env for the build
# step. Configure-only injection is not enough — a dep that clobbers
# CMAKE_C_FLAGS with its own -D (opus passes /arch:AVX2 that way) drops the
# toolchain /winsysroot flag, and clang-cl then cannot find CRT/SDK headers
# while compiling.
set(ENV{PATH} "${NASM_DIR}${XER_HOST_PATHSEP}${NINJA_DIR}${XER_HOST_PATHSEP}${LLVM_BIN}${XER_HOST_PATHSEP}${XER_EP_PATH_TAIL}")
file(GLOB _xwin_incs
    "${XWIN_ROOT}/VC/Tools/MSVC/*/include"
    "${XWIN_ROOT}/Windows Kits/10/Include/*/ucrt"
    "${XWIN_ROOT}/Windows Kits/10/Include/*/um"
    "${XWIN_ROOT}/Windows Kits/10/Include/*/shared"
    "${XWIN_ROOT}/Windows Kits/10/Include/*/winrt")
file(GLOB _xwin_libs
    "${XWIN_ROOT}/VC/Tools/MSVC/*/lib/x64"
    "${XWIN_ROOT}/Windows Kits/10/Lib/*/ucrt/x64"
    "${XWIN_ROOT}/Windows Kits/10/Lib/*/um/x64")
list(JOIN _xwin_incs ";" _xwin_incenv)
list(JOIN _xwin_libs ";" _xwin_libenv)
set(ENV{INCLUDE} "${_xwin_incenv}")
set(ENV{LIB} "${_xwin_libenv}")
# llvm-rc needs a writable temp dir; the caller env may lack TMP/TEMP.
if(CMAKE_HOST_UNIX)
    file(MAKE_DIRECTORY "/tmp")
else()
    file(MAKE_DIRECTORY "C:/tmp")
    set(ENV{TMP} "C:\\tmp")
    set(ENV{TEMP} "C:\\tmp")
endif()

execute_process(
    COMMAND "${CMAKE_COMMAND}" --build "${BINARY_DIR}"
    RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
    message(FATAL_ERROR "build failed: ${rc}")
endif()
