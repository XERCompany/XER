include(${CMAKE_CURRENT_LIST_DIR}/EpCleanPath.cmake)
# ep_meson configure+build wrapper: meson build with the clang-cl toolchain
# through a generated native file. Toolchain bin dirs go into PATH so meson
# finds clang-cl/ninja/nasm and python.
# cmake must be reachable too — meson falls back to the cmake dependency
# method for libs that ship a config package but no .pc file (expat).
get_filename_component(_cmake_dir "${CMAKE_COMMAND}" DIRECTORY)
set(ENV{PATH} "${LLVM_BIN}${XER_HOST_PATHSEP}${NINJA_DIR}${XER_HOST_PATHSEP}${PYTHON_DIR}${XER_HOST_PATHSEP}${PYTHON_DIR}/Scripts${XER_HOST_PATHSEP}${NASM_DIR}${XER_HOST_PATHSEP}${PKGCONFIG_DIR}${XER_HOST_PATHSEP}${_cmake_dir}${XER_HOST_PATHSEP}${XER_EP_PATH_TAIL}")
# system dependencies come from the shared prefix only — never let meson
# fetch wrap subprojects
if(CMAKE_HOST_WIN32)
    set(ENV{PKG_CONFIG_PATH} "${INSTALL_PREFIX}/lib/pkgconfig;${INSTALL_PREFIX}/share/pkgconfig")
else()
    set(ENV{PKG_CONFIG_PATH} "${INSTALL_PREFIX}/lib/pkgconfig:${INSTALL_PREFIX}/share/pkgconfig")
endif()
set(ENV{CMAKE_PREFIX_PATH} "${INSTALL_PREFIX}")
# meson's cmake-dependency probe would otherwise default to "Unix Makefiles"
# / ancient VS generators — pin the same generator the whole superbuild uses.
set(ENV{CMAKE_GENERATOR} "Ninja")
# INCLUDE/LIB mirror the xwin splat roots for meson's own compile/link probes
# (raw lld-link sees no -libpath from the native file).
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
set(ENV{INCLUDE} "${INSTALL_PREFIX}/include;${_xwin_incenv}")
set(ENV{LIB} "${INSTALL_PREFIX}/lib;${_xwin_libenv}")
if(CMAKE_HOST_UNIX)
    file(MAKE_DIRECTORY "/tmp")
else()
    file(MAKE_DIRECTORY "C:/tmp")
    set(ENV{TMP} "C:\\tmp")
    set(ENV{TEMP} "C:\\tmp")
endif()

# meson machine file for the clang-cl + xwin toolchain. On a posix host
# this is a genuine cross compile (linux build machine -> windows host), so
# meson must treat it as one: a native file would make meson execute the
# Windows sanity-check binary and fail before setup even starts.
file(WRITE "${BINARY_DIR}/xer-machine.ini"
"[binaries]\n\
c = ['clang-cl', '/winsysroot', '${XWIN_ROOT}', '/MT']\n\
cpp = ['clang-cl', '/winsysroot', '${XWIN_ROOT}', '/MT']\n\
c_ld = 'lld-link'\n\
cpp_ld = 'lld-link'\n\
ar = 'llvm-lib'\n\
pkg-config = 'pkg-config'\n\
cmake = 'cmake'\n\
\n\
[built-in options]\n\
c_args = ['-I${INSTALL_PREFIX}/include', '-D_USE_MATH_DEFINES']\n\
cpp_args = ['-I${INSTALL_PREFIX}/include', '-D_USE_MATH_DEFINES']\n\
c_link_args = ['/libpath:${INSTALL_PREFIX}/lib']\n\
cpp_link_args = ['/libpath:${INSTALL_PREFIX}/lib']\n\
\n\
[host_machine]\n\
system = 'windows'\n\
cpu_family = 'x86_64'\n\
cpu = 'x86_64'\n\
endian = 'little'\n")
if(CMAKE_HOST_UNIX)
    set(_machine_file_arg --cross-file "${BINARY_DIR}/xer-machine.ini")
else()
    set(_machine_file_arg --native-file "${BINARY_DIR}/xer-machine.ini")
endif()

set(opts "")
if(EXISTS "${MESON_OPTIONS_FILE}")
    file(STRINGS "${MESON_OPTIONS_FILE}" opts)
endif()
set(reconfigure_flag "")
if(EXISTS "${BINARY_DIR}/build.ninja")
    set(reconfigure_flag --reconfigure)
endif()
execute_process(
    COMMAND meson setup "${BINARY_DIR}" "${SOURCE_DIR}"
        ${_machine_file_arg}
        --prefix "${INSTALL_PREFIX}"
        --default-library static
        --buildtype release
        -Db_vscrt=mt
        --libdir lib
        --wrap-mode=nofallback
        ${reconfigure_flag}
        ${opts}
    RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
    message(FATAL_ERROR "meson setup failed")
endif()
execute_process(COMMAND meson compile -C "${BINARY_DIR}" RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
    message(FATAL_ERROR "meson compile failed")
endif()
execute_process(COMMAND meson install -C "${BINARY_DIR}" --no-rebuild RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
    message(FATAL_ERROR "meson install failed")
endif()

# Parallel installs share the prefix. Only fix up this project's files.
file(STRINGS "${BINARY_DIR}/meson-logs/install-log.txt" installed_files)
set(pc_files "")
foreach(entry IN LISTS installed_files)
    file(TO_CMAKE_PATH "${entry}" installed)
    get_filename_component(dir "${installed}" DIRECTORY)
    get_filename_component(filename "${installed}" NAME)
    if(dir STREQUAL "${INSTALL_PREFIX}/lib" AND filename MATCHES "^lib(.+)\\.a$")
        file(COPY_FILE "${installed}" "${dir}/${CMAKE_MATCH_1}.lib" ONLY_IF_DIFFERENT)
    elseif(dir STREQUAL "${INSTALL_PREFIX}/lib/pkgconfig" AND filename MATCHES "\\.pc$")
        list(APPEND pc_files "${installed}")
    endif()
endforeach()

# Use MSVC library names in the installed pkg-config metadata.
foreach(pc ${pc_files})
    file(READ "${pc}" pc_content)
    set(pc_orig "${pc_content}")
    string(REGEX REPLACE "lib/lib([a-z0-9_+.-]+)\\.a" "lib/\\1.lib" pc_content "${pc_content}")
    string(REGEX REPLACE "[A-Za-z]:/[^ ;]*/lib/([a-z0-9_+.-]+)\\.lib" "-l\\1" pc_content "${pc_content}")
    if(NOT pc_content STREQUAL pc_orig)
        file(WRITE "${pc}" "${pc_content}")
    endif()
endforeach()
