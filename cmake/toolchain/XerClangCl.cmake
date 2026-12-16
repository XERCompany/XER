# XerClangCl.cmake — compiler toolchain for every XER dependency build.
#
# clang-cl from the llvm-project release plus the xwin MSVC/SDK sysroot.
# No Visual Studio, no vcpkg, no MSYS2 anywhere in the graph.
# Provision the roots first:  powershell -File Install.ps1
#
# Discovery order (first hit wins):
#   1. -DXER_LLVM_ROOT / -DXER_XWIN_ROOT cache overrides
#   2. <repo>/third_party/toolchains/{llvm-project,xwin}

cmake_minimum_required(VERSION 3.21)

set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR AMD64)
# without a version, cross-mode probes (libzmq winver detection et al)
# expand empty and poison compile flags
set(CMAKE_SYSTEM_VERSION 10.0)

get_filename_component(_xer_repo "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)

if(NOT XER_LLVM_ROOT)
    set(XER_LLVM_ROOT "${_xer_repo}/third_party/toolchains/llvm-project")
endif()
if(NOT XER_XWIN_ROOT)
    set(XER_XWIN_ROOT "${_xer_repo}/third_party/toolchains/xwin")
endif()

if(NOT EXISTS "${XER_LLVM_ROOT}/bin/clang-cl.exe")
    message(FATAL_ERROR
        "XerClangCl: clang-cl not found at ${XER_LLVM_ROOT}/bin/clang-cl.exe\n"
        "Run Install.ps1 first (or pass -DXER_LLVM_ROOT=...).")
endif()
if(NOT EXISTS "${XER_XWIN_ROOT}/Windows Kits")
    message(FATAL_ERROR
        "XerClangCl: xwin sysroot not found at ${XER_XWIN_ROOT}\n"
        "Run Install.ps1 first (or pass -DXER_XWIN_ROOT=...).")
endif()
file(TO_CMAKE_PATH "${XER_LLVM_ROOT}" XER_LLVM_ROOT)
file(TO_CMAKE_PATH "${XER_XWIN_ROOT}" XER_XWIN_ROOT)

set(CMAKE_C_COMPILER "${XER_LLVM_ROOT}/bin/clang-cl.exe")
set(CMAKE_CXX_COMPILER "${XER_LLVM_ROOT}/bin/clang-cl.exe")
set(CMAKE_LINKER "${XER_LLVM_ROOT}/bin/lld-link.exe")
set(CMAKE_AR "${XER_LLVM_ROOT}/bin/llvm-lib.exe")
set(CMAKE_MT "${XER_LLVM_ROOT}/bin/llvm-mt.exe")
set(CMAKE_RC_COMPILER "${XER_LLVM_ROOT}/bin/llvm-rc.exe")
set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT Embedded)
# static CRT everywhere — xwin ucrt.lib lacks import stubs for part of the
# CRT surface, which makes /MD dllimport references unresolvable at link time.
# /MT eliminates dllimport CRT references entirely and matches the fully
# static dependency philosophy.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")
# CMAKE_MSVC_RUNTIME_LIBRARY only takes effect under CMP0091 NEW; dependency
# configures force it via -DCMAKE_POLICY_DEFAULT_CMP0091=NEW so the /MD(d)
# defaults are never injected into per-config flags (they would otherwise
# silently override /MT — last flag wins). Projects that still slip an OLD
# policy into enable_language are covered by the rules-override below.
set(CMAKE_USER_MAKE_RULES_OVERRIDE "${CMAKE_CURRENT_LIST_DIR}/XerClangCl-rules.cmake")

# /winsysroot is the single switch wiring BOTH the MSVC CRT and the Windows
# SDK include+lib trees (xwin splat --use-winsysroot-style). Splat paths
# carry no spaces, so plain concatenation is safe.
set(CMAKE_C_FLAGS_INIT "/winsysroot ${XER_XWIN_ROOT} /MT")
set(CMAKE_CXX_FLAGS_INIT "/winsysroot ${XER_XWIN_ROOT} /MT")

# llvm-rc knows no winsysroot — feed it the same splat include roots
# explicitly or .rc files pulling <winver.h> et al fail to preprocess.
file(GLOB _xer_rc_incs
    "${XER_XWIN_ROOT}/VC/Tools/MSVC/*/include"
    "${XER_XWIN_ROOT}/Windows Kits/10/Include/*/ucrt"
    "${XER_XWIN_ROOT}/Windows Kits/10/Include/*/um"
    "${XER_XWIN_ROOT}/Windows Kits/10/Include/*/shared"
    "${XER_XWIN_ROOT}/Windows Kits/10/Include/*/winrt")
set(_xer_rc_flags "")
foreach(_p IN LISTS _xer_rc_incs)
    string(APPEND _xer_rc_flags " -I\"${_p}\"")
endforeach()
string(STRIP "${_xer_rc_flags}" _xer_rc_flags)
set(CMAKE_RC_FLAGS_INIT "${_xer_rc_flags}")

# DLL/exe links go through raw lld-link (cmake -E vs_link_*), bypassing the
# clang-cl driver — /winsysroot-derived libpaths never reach them. Pass the
# same splat roots via -libpath so linking never depends on a LIB env var.
file(GLOB _xer_crt_libs
    "${XER_XWIN_ROOT}/VC/Tools/MSVC/*/lib/x64"
    "${XER_XWIN_ROOT}/Windows Kits/10/lib/*/ucrt/x64"
    "${XER_XWIN_ROOT}/Windows Kits/10/lib/*/um/x64")
set(_xer_libpaths "")
foreach(_p IN LISTS _xer_crt_libs)
    string(APPEND _xer_libpaths " -libpath:\"${_p}\"")
endforeach()
string(STRIP "${_xer_libpaths}" _xer_libpaths)

set(CMAKE_EXE_LINKER_FLAGS_INIT "-fuse-ld=lld ${_xer_libpaths}")
set(CMAKE_SHARED_LINKER_FLAGS_INIT "-fuse-ld=lld ${_xer_libpaths}")
set(CMAKE_MODULE_LINKER_FLAGS_INIT "-fuse-ld=lld ${_xer_libpaths}")
