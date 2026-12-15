# ep_meson configure+build wrapper: meson build with the clang-cl toolchain
# through a generated native file. Toolchain bin dirs go into PATH so meson
# finds clang-cl/ninja/nasm and python.
set(ENV{PATH} "${LLVM_BIN};${NINJA_DIR};${PYTHON_DIR};${PYTHON_DIR}/Scripts;${NASM_DIR};${PREFIX_BIN};$ENV{PATH}")
# system dependencies come from the shared prefix only — never let meson
# fetch wrap subprojects
set(ENV{PKG_CONFIG_PATH} "${INSTALL_PREFIX}/lib/pkgconfig")
set(ENV{CMAKE_PREFIX_PATH} "${INSTALL_PREFIX}")

# meson native file for the clang-cl + xwin cross-none toolchain
file(WRITE "${BINARY_DIR}/xer-native.ini"
"[binaries]\n\
c = ['clang-cl', '/winsysroot', '${XWIN_ROOT}']\n\
cpp = ['clang-cl', '/winsysroot', '${XWIN_ROOT}']\n\
c_ld = 'lld-link'\n\
cpp_ld = 'lld-link'\n\
ar = 'llvm-lib'\n\
\n\
[host_machine]\n\
system = 'windows'\n\
cpu_family = 'x86_64'\n\
cpu = 'x86_64'\n\
endian = 'little'\n")

set(opts "")
if(EXISTS "${MESON_OPTIONS_FILE}")
    file(STRINGS "${MESON_OPTIONS_FILE}" opts)
endif()
if(NOT EXISTS "${BINARY_DIR}/build.ninja")
    execute_process(
        COMMAND meson setup "${BINARY_DIR}" "${SOURCE_DIR}"
            --native-file "${BINARY_DIR}/xer-native.ini"
            --prefix "${INSTALL_PREFIX}"
            --default-library static
            --buildtype release
            --libdir lib
            --wrap-mode=nofallback
            ${opts}
        RESULT_VARIABLE rc)
    if(NOT rc EQUAL 0)
        message(FATAL_ERROR "meson setup failed")
    endif()
endif()
execute_process(COMMAND meson compile -C "${BINARY_DIR}" RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
    message(FATAL_ERROR "meson compile failed")
endif()
execute_process(COMMAND meson install -C "${BINARY_DIR}" --no-rebuild RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
    message(FATAL_ERROR "meson install failed")
endif()

# meson misdetects clang-cl as gcc-style clang and emits unix-style lib*.a
# archives; consumers expect MSVC-style *.lib — rename everything installed.
file(GLOB a_libs "${INSTALL_PREFIX}/lib/lib*.a")
foreach(a ${a_libs})
    get_filename_component(base "${a}" NAME_WE)
    string(REGEX REPLACE "^lib" "" base "${base}")
    file(RENAME "${a}" "${INSTALL_PREFIX}/lib/${base}.lib")
endforeach()
