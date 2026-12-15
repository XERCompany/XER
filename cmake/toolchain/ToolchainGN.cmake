# ToolchainGN.cmake — helpers for gn/ninja-built dependencies (skia, v8).
#
# These libraries ship no CMake build; their native flow is:
#   gn gen <out> --args='<k=v ...>'   then   ninja -C <out> <target>
# Both tools come from third_party/toolchains/ (provisioned by Install.ps1).
#
# The helpers assemble the gn argument string for the clang-cl+xwin
# toolchain and emit the build/install commands used by ExternalProject
# entries in tools/build-deps.

include_guard(GLOBAL)

get_filename_component(_xer_repo "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(XER_TOOLCHAINS "${_xer_repo}/third_party/toolchains")
set(XER_GN "${XER_TOOLCHAINS}/gn/gn.exe")
set(XER_NINJA "${XER_TOOLCHAINS}/ninja/ninja.exe")
set(XER_LLVM "${XER_TOOLCHAINS}/llvm-project")
set(XER_XWIN "${XER_TOOLCHAINS}/xwin")

# xer_gn_toolchain_args(<out-var>)
# Common gn args that point the build at clang-cl + the xwin sysroot.
# Chromium-family gn builds understand clang_base_path plus the win_vc /
# win_sdk pair (skia); v8 uses the same keys through its own toolchain.
function(xer_gn_toolchain_args out_var)
    file(TO_CMAKE_PATH "${XER_LLVM}" _llvm)
    file(TO_CMAKE_PATH "${XER_XWIN}" _xwin)
    set(_args
        "is_debug=false"
        "is_official_build=true"
        "target_cpu=\"x64\""
        "is_clang=true"
        "clang_base_path=\"${_llvm}\""
        "clang_use_chrome_plugins=false"
        "win_vc=\"${_xwin}/VC/Tools/MSVC/14.44.17.14\""
        "win_sdk=\"${_xwin}/Windows Kits/10\""
        "win_sdk_version=\"10.0.22621.0\""
        "use_lld=true"
        "treat_warnings_as_errors=false"
    )
    string(REPLACE ";" " " _args "${_args}")
    set(${out_var} "${_args}" PARENT_SCOPE)
endfunction()

# xer_gn_env(<out-var>)
# gn/ninja must find clang-cl and lld-link on PATH.
function(xer_gn_env out_var)
    file(TO_NATIVE_PATH "${XER_LLVM}/bin" _llvmbin)
    set(${out_var} "PATH=${_llvmbin};$ENV{PATH}" PARENT_SCOPE)
endfunction()

# xer_install_tree(<src-include-root> <prefix>)
# Installation for gn libs is a plain copy: headers keep their tree shape,
# archives land in <prefix>/lib. Used as a cmake -P script argument pair.
function(xer_gn_install_include SRC_ROOT DST_PREFIX PATTERN_LIST)
    foreach(pat IN LISTS PATTERN_LIST)
        file(GLOB_RECURSE _hits RELATIVE "${SRC_ROOT}" "${SRC_ROOT}/${pat}")
        foreach(h IN LISTS _hits)
            get_filename_component(_dir "${h}" DIRECTORY)
            file(INSTALL "${SRC_ROOT}/${h}"
                 DESTINATION "${DST_PREFIX}/include/${_dir}")
        endforeach()
    endforeach()
endfunction()
