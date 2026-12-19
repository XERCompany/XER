include(${CMAKE_CURRENT_LIST_DIR}/EpCleanPath.cmake)
# ep_cmake configure wrapper: injects toolchain bin dirs into PATH so
# find_program-based detection (nasm for libaom et al) works, then runs the
# real cmake configure. Per-dep defines arrive as a file path in DEFINES to
# dodge semicolon splitting inside ExternalProject command lines.
set(ENV{PATH} "${NASM_DIR}${XER_HOST_PATHSEP}${NINJA_DIR}${XER_HOST_PATHSEP}${LLVM_BIN}${XER_HOST_PATHSEP}${XER_EP_PATH_TAIL}")
if(CMAKE_HOST_WIN32)
    set(_pcsep ";")
else()
    set(_pcsep ":")
endif()
if(PKGCONFIG_DIR)
    set(ENV{PATH} "${PKGCONFIG_DIR}${XER_HOST_PATHSEP}$ENV{PATH}")
endif()
set(ENV{PKG_CONFIG_PATH} "${INSTALL_PREFIX}/lib/pkgconfig${_pcsep}${INSTALL_PREFIX}/share/pkgconfig")
set(ENV{PKG_CONFIG_LIBDIR} "${INSTALL_PREFIX}/lib/pkgconfig${_pcsep}${INSTALL_PREFIX}/share/pkgconfig")

# INCLUDE/LIB env vars survive even when a dep clobbers CMAKE_*_FLAGS via
# its own -D defines (opus passes CMAKE_C_FLAGS=/arch:AVX2 which wipes the
# toolchain's /winsysroot init flags) — clang-cl reads INCLUDE/LIB exactly
# like cl, and vs_link_exe forwards LIB to lld-link's search path.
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
if(CMAKE_HOST_UNIX)
    file(MAKE_DIRECTORY "/tmp")
else()
    file(MAKE_DIRECTORY "C:/tmp")
    set(ENV{TMP} "C:\\tmp")
    set(ENV{TEMP} "C:\\tmp")
endif()

set(defs "")
if(EXISTS "${DEFINES}")
    file(STRINGS "${DEFINES}" defs)
endif()
execute_process(
    COMMAND "${CMAKE_COMMAND}" -G Ninja -S "${SOURCE_DIR}" -B "${BINARY_DIR}"
        -DCMAKE_SYSTEM_VERSION=10.0
        "-DCMAKE_TOOLCHAIN_FILE=${TOOLCHAIN_FILE}"
        -DCMAKE_BUILD_TYPE=Release
        -DBUILD_SHARED_LIBS=OFF
        -DBUILD_TESTING=OFF
        -DCMAKE_POLICY_DEFAULT_CMP0091=NEW
        "-DCMAKE_INSTALL_PREFIX=${INSTALL_PREFIX}"
        "-DCMAKE_MAKE_PROGRAM=${NINJA_EXE}"
        ${defs}
    RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
    message(FATAL_ERROR "configure failed: ${rc}")
endif()
