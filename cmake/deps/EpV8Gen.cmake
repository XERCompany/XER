# EpV8Gen.cmake — gn gen for the v8 monolith.
#
#   cmake -DV8_SRC=<v8 checkout> -DOUT=<out dir>
#         -DGN=<gn.exe> -DLLVM=<llvm root> -DXWIN=<xwin root>
#         -P EpV8Gen.cmake
#
# The gn args pin the build to the project clang + xwin sysroot (no
# system MSVC/SDK) and a fully static, self-contained monolith
# (embedded snapshot, no icu data file, no wasm — ServerAudio effect
# scripts need core JS only).

if(NOT V8_SRC OR NOT OUT OR NOT GN)
    message(FATAL_ERROR "EpV8Gen: V8_SRC/OUT/GN required")
endif()

file(TO_CMAKE_PATH "${LLVM}" _llvm)
file(TO_CMAKE_PATH "${XWIN}" _xwin)
file(TO_NATIVE_PATH "${LLVM}/bin" _llvmbin)

set(ENV{PATH} "${_llvmbin};$ENV{PATH}")
set(ENV{DEPOT_TOOLS_WIN_TOOLCHAIN} "0")
set(ENV{TMP} "C:/tmp")
set(ENV{TEMP} "C:/tmp")

set(_args
    "is_debug=false"
    "is_official_build=true"
    "target_cpu=\"x64\""
    "is_component_build=false"
    "is_clang=true"
    "clang_base_path=\"${_llvm}\""
    "clang_use_chrome_plugins=false"
    "use_lld=true"
    "v8_monolithic=true"
    "v8_static_library=true"
    "v8_use_external_startup_data=false"
    "v8_enable_i18n_support=false"
    "v8_enable_webassembly=false"
    "v8_enable_sandbox=false"
    "v8_enable_pointer_compression=false"
    "use_custom_libcxx=false"
    "use_sysroot=false"
    "treat_warnings_as_errors=false"
    "visual_studio_version=\"2022\""
    "visual_studio_path=\"${_xwin}/VC/Tools/MSVC/14.44.17.14\""
    "windows_sdk_path=\"${_xwin}/Windows Kits/10\""
    "winsdk_version=\"10.0.22621.0\""
)
string(REPLACE ";" " " _args "${_args}")

message(STATUS "EpV8Gen: gn gen ${OUT}")
execute_process(
    COMMAND "${GN}" gen "${OUT}" "--args=${_args}"
    WORKING_DIRECTORY "${V8_SRC}"
    RESULT_VARIABLE _rc)
if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "EpV8Gen: gn gen failed (${_rc})")
endif()
message(STATUS "EpV8Gen: done")
