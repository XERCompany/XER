include(${CMAKE_CURRENT_LIST_DIR}/EpCleanPath.cmake)
# EpSkiaGen.cmake — deps sync + gn gen for skia.
#
#   cmake -DSKIA_SRC=<skia checkout> -DOUT=<out dir>
#         -DGN=<gn.exe> -DLLVM=<llvm root> -DPYTHON_DIR=<python dir>
#         -DFAUX_VS=<fauxvs root> -DVC_VER=<msvc version>
#         -DFAUX_SDK=<fauxsdk root> -DSDK_VER=<sdk version>
#         -DPREFIX=<third_party/prefix> -P EpSkiaGen.cmake
#
# Pins the build to the project clang-cl toolchain through skia's own gn
# args (clang_win / win_vc / win_sdk). The faux* roots are junction views
# that give gn the classic "VC/Tools/MSVC/<ver>" + "Windows Kits/10"
# layout it expects. Bundled thirdparty deps are synced by
# tools/git-sync-deps, so no system-* overrides are needed.

if(NOT SKIA_SRC OR NOT OUT OR NOT GN OR NOT PYTHON_DIR)
    message(FATAL_ERROR "EpSkiaGen: SKIA_SRC/OUT/GN/PYTHON_DIR required")
endif()

file(TO_CMAKE_PATH "${LLVM}" _llvm)
file(TO_CMAKE_PATH "${FAUX_VS}" _fauxvs)
file(TO_CMAKE_PATH "${FAUX_SDK}" _fauxsdk)
file(TO_NATIVE_PATH "${LLVM}/bin" _llvmbin)

set(ENV{PATH} "${_llvmbin};${PYTHON_DIR};${XER_EP_PATH_TAIL}")
set(ENV{DEPOT_TOOLS_WIN_TOOLCHAIN} "0")
set(ENV{MSYS2_ARG_CONV_EXCL} "*")
set(ENV{TMP} "C:/tmp")
set(ENV{TEMP} "C:/tmp")

# thirdparty sources (bundled zlib/png/jpeg/webp/expat/etc.) — skia's own
# sync script, skipped on re-runs.
if(NOT EXISTS "${SKIA_SRC}/third_party/externals/libpng/CMakeLists.txt")
    message(STATUS "EpSkiaGen: git-sync-deps ...")
    execute_process(
        COMMAND "${PYTHON_DIR}/python.exe" "tools/git-sync-deps"
        WORKING_DIRECTORY "${SKIA_SRC}"
        RESULT_VARIABLE _sd_rc)
    if(NOT _sd_rc EQUAL 0)
        message(FATAL_ERROR "EpSkiaGen: git-sync-deps failed (${_sd_rc})")
    endif()
endif()

set(_args
    "is_debug=false"
    "is_official_build=true"
    "target_cpu=\"x64\""
    "is_component_build=false"
    "treat_warnings_as_errors=false"
    "clang_win=\"${_llvm}\""
    "win_vc=\"${_fauxvs}/VC\""
    "win_toolchain_version=\"${VC_VER}\""
    "win_sdk=\"${_fauxsdk}/Windows Kits/10\""
    "win_sdk_version=\"${SDK_VER}\""
    "skia_use_partition_alloc=false"
    "skia_use_direct3d=true"
    "skia_enable_gpu=true"
    "skia_enable_pdf=true"
    "skia_enable_tools=false"
    "skia_enable_skottie=true"
    "skia_enable_svg=true"
    "skia_use_expat=true"
    "skia_use_lua=false"
    "skia_use_piex=false"
    "skia_use_fontconfig=false"
    "skia_enable_fontmgr_win=false"
    "skia_use_icu=false"
    "skia_enable_skshaper=true"
    "skia_use_harfbuzz=true"
    "skia_use_freetype=true"
    "extra_cflags=[\"-fms-extensions\"]"
    "extra_cflags_cc=[\"-fms-extensions\"]"
)
string(REPLACE ";" " " _args "${_args}")

message(STATUS "EpSkiaGen: gn gen ${OUT}")
execute_process(
    COMMAND "${GN}" gen "${OUT}" "--args=${_args}"
    WORKING_DIRECTORY "${SKIA_SRC}"
    RESULT_VARIABLE _rc)
if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "EpSkiaGen: gn gen failed (${_rc})")
endif()
message(STATUS "EpSkiaGen: done")
