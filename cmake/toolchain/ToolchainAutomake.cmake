# ToolchainAutomake.cmake — helpers for configure/make dependencies
# (ffmpeg, icu) that ship autotools instead of cmake/gn.
#
# The posix shim in third_party/toolchains/posix provides busybox sh +
# coreutils + GNU make; the compiler is the same clang-cl/xwin pair used
# everywhere else. ffmpeg is driven with --toolchain=msvc so it produces
# real .lib archives, one per av* component, static only, no programs/tests.

include_guard(GLOBAL)

get_filename_component(_xer_repo "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(XER_TOOLCHAINS "${_xer_repo}/third_party/toolchains")
set(XER_POSIX "${XER_TOOLCHAINS}/posix")
set(XER_LLVM "${XER_TOOLCHAINS}/llvm-project")
set(XER_XWIN "${XER_TOOLCHAINS}/xwin")

# xer_automake_env(<out-var>)
# Environment for configure scripts: busybox applets first (sh/sed/awk/...),
# then llvm bin so clang is resolvable. busybox uname reports windows_nt —
# ffmpeg configure therefore needs --target-os=mingw64 + --enable-cross-compile.
function(xer_automake_env out_var)
    file(TO_NATIVE_PATH "${XER_POSIX}" _posix)
    file(TO_NATIVE_PATH "${XER_LLVM}/bin" _llvmbin)
    file(TO_NATIVE_PATH "${XER_XWIN}" _xwin)
    # -imsvc form because configure passes flags to clang (gcc-style driver
    # flags) rather than clang-cl in some probe paths; winsysroot covers the
    # clang-cl invocations.
    set(_cflags
        "/winsysroot ${_xwin} -fms-compatibility-version=19.44")
    set(${out_var}
        "PATH=${_posix};${_llvmbin};$ENV{PATH}"
        "CC=clang-cl"
        "CXX=clang-cl"
        "AR=llvm-lib"
        "LD=lld-link"
        "CFLAGS=${_cflags}"
        "CXXFLAGS=${_cflags}"
        PARENT_SCOPE)
endfunction()

# xer_automake_commands(<src> <build> — returns configure/build/install
# command triplets suitable for ExternalProject. The configure step runs
# through busybox sh explicitly so no MSYS2 ever enters the graph.
function(xer_automake_sh out_var)
    set(${out_var} "${XER_POSIX}/sh.exe" PARENT_SCOPE)
endfunction()
