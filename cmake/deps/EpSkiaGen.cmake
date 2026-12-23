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

# gn/build scripts invoke `python3`; the machine only ships python.exe —
# shim dir with a real python3.exe copy + .bat fallback (same trick as
# EpV8Fetch; without it gn resolves the Microsoft Store stub).
set(_shim "${OUT}/../shim")
file(MAKE_DIRECTORY "${_shim}")
if(CMAKE_HOST_UNIX)
    # system python3 is a real interpreter here — no exe shim needed
    find_program(_python3 python3 REQUIRED)
else()
    if(NOT EXISTS "${_shim}/python3.exe")
        execute_process(COMMAND "${CMAKE_COMMAND}" -E copy
            "${PYTHON_DIR}/python.exe" "${_shim}/python3.exe")
    endif()
    string(REPLACE "/" "\\" _py "${PYTHON_DIR}/python.exe")
    file(WRITE "${_shim}/python3.bat"
    "@echo off\r\n\"${_py}\" %*\r\n")
    set(_python3 "${PYTHON_DIR}/python.exe")
endif()

# the :skia.h action calls gn/find_headers.py which subprocess()es
# <skia>/bin/gn — Windows appends .exe, so drop the toolchain gn there.
if(NOT EXISTS "${SKIA_SRC}/bin/gn.exe")
    execute_process(COMMAND "${CMAKE_COMMAND}" -E copy
        "${GN}" "${SKIA_SRC}/bin/gn.exe")
endif()

# the system() third-party groups emit bare `libs` names (png/z/jpeg/
# freetype/...) that reach real link steps (fiddle_examples.exe etc.).
# lib_switch="" in skia's win toolchain, and lld-link — unlike link.exe —
# does NOT append .lib to extensionless inputs, so the files must exist
# under the bare names. Copy the prefix archives extensionless into a
# private lib dir and hand it to the linker through extra_ldflags.
set(_syslibs "${OUT}/../syslibs")
file(MAKE_DIRECTORY "${_syslibs}")
foreach(_pair IN ITEMS
        "png=libpng16_static" "jpeg=jpeg-static" "z=zlibstatic"
        "webp=libwebp" "webpdecoder=libwebpdecoder"
        "webpdemux=libwebpdemux" "webpmux=libwebpmux"
        "freetype=freetype" "expat=libexpatMD"
        "harfbuzz=harfbuzz" "harfbuzz-subset=harfbuzz-subset")
    string(REPLACE "=" ";" _kv "${_pair}")
    list(GET _kv 0 _alias)
    list(GET _kv 1 _real)
    if(EXISTS "${PREFIX}/lib/${_real}.lib"
       AND NOT EXISTS "${_syslibs}/${_alias}")
        execute_process(COMMAND "${CMAKE_COMMAND}" -E copy
            "${PREFIX}/lib/${_real}.lib" "${_syslibs}/${_alias}")
    endif()
endforeach()
file(TO_CMAKE_PATH "${_syslibs}" _syslibs_fwd)

set(ENV{PATH} "${_llvmbin}${XER_HOST_PATHSEP}${_shim}${XER_HOST_PATHSEP}${PYTHON_DIR}${XER_HOST_PATHSEP}${XER_EP_PATH_TAIL}")
set(ENV{DEPOT_TOOLS_WIN_TOOLCHAIN} "0")
set(ENV{MSYS2_ARG_CONV_EXCL} "*")
set(ENV{TMP} "C:/tmp")
set(ENV{TEMP} "C:/tmp")

# A partial parallel sync can leave libpng present while other checkouts failed.
file(SHA256 "${SKIA_SRC}/DEPS" _deps_hash)
set(_sync_stamp "${SKIA_SRC}/third_party/externals/.xer-sync")
set(_synced_hash "")
if(EXISTS "${_sync_stamp}")
    file(READ "${_sync_stamp}" _synced_hash)
endif()
if(NOT _synced_hash STREQUAL _deps_hash)
    if(CMAKE_HOST_WIN32)
        # Dawn test paths exceed MAX_PATH. Preserve inherited Git options.
        set(_idx "$ENV{GIT_CONFIG_COUNT}")
        if(_idx STREQUAL "")
            set(_idx 0)
        endif()
        math(EXPR _count "${_idx} + 1")
        set(ENV{GIT_CONFIG_KEY_${_idx}} "core.longpaths")
        set(ENV{GIT_CONFIG_VALUE_${_idx}} "true")
        set(ENV{GIT_CONFIG_COUNT} "${_count}")
    endif()
    message(STATUS "EpSkiaGen: git-sync-deps ...")
    execute_process(
        COMMAND "${_python3}" "tools/git-sync-deps"
        WORKING_DIRECTORY "${SKIA_SRC}"
        RESULT_VARIABLE _sd_rc)
    if(NOT _sd_rc EQUAL 0)
        message(FATAL_ERROR "EpSkiaGen: git-sync-deps failed (${_sd_rc})")
    endif()
    file(WRITE "${_sync_stamp}" "${_deps_hash}")
endif()

if(CMAKE_HOST_UNIX)
    set(_skia_target_os "target_os=\"win\"")
else()
    set(_skia_target_os "")
endif()
set(_args
    "is_debug=false"
    "is_official_build=true"
    "target_cpu=\"x64\""
    "${_skia_target_os}"
    "is_component_build=false"
    "clang_win=\"${_llvm}\""
    # skip the exec_script(python3) probes in BUILDCONFIG — they also fire
    # inside `gn desc` (gen/skia.h action) where PATH control is fragile.
    "clang_win_version=\"21\""
    "win_vc=\"${_fauxvs}/VC\""
    "win_toolchain_version=\"${VC_VER}\""
    "win_sdk=\"${_fauxsdk}/Windows Kits/10\""
    "win_sdk_version=\"${SDK_VER}\""
    "skia_use_partition_alloc=false"
    "skia_use_direct3d=true"
    "skia_use_xps=false"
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
    # skia links the shared prefix libraries (like the rest of deps) —
    # only fonts/icu/... that have no prefix build stay bundled.
    "skia_use_system_expat=true"
    "skia_use_system_harfbuzz=true"
    "skia_use_system_libjpeg_turbo=true"
    "skia_use_system_libpng=true"
    "skia_use_system_libwebp=true"
    "skia_use_system_zlib=true"
    "skia_use_system_icu=false"
    # the freetype system() block is the only one honouring path args;
    # for the rest the include dirs ride extra_cflags below.
    "skia_use_system_freetype2=true"
    "skia_system_freetype2_include_path=\"${PREFIX}/include/freetype2\""
    "skia_system_freetype2_lib=\"freetype\""
    # system() groups only emit bare `libs` (no include_dirs) — the libs
    # resolve at the XER link via deps_compat; headers come from the
    # prefix include tree (harfbuzz keeps its own subdir).
    "extra_cflags=[\"-fms-extensions\",\"-I${PREFIX}/include\",\"-I${PREFIX}/include/harfbuzz\",\"-I${PREFIX}/include/freetype2\"]"
    "extra_cflags_cc=[\"-fms-extensions\",\"-I${PREFIX}/include\",\"-I${PREFIX}/include/harfbuzz\",\"-I${PREFIX}/include/freetype2\"]"
    # resolve the bare `libs` names (png/z/jpeg/webp...) emitted by the
    # system() third-party groups against the prefix-backed syslibs dir,
    # plus the transitive deps the prefix archives drag in (webp sse41
    # helpers, bzip2/brotli inside prefix freetype).
    "extra_ldflags=[\"/libpath:${_syslibs_fwd}\",\"${PREFIX}/lib/bz2.lib\",\"${PREFIX}/lib/brotlidec.lib\",\"${PREFIX}/lib/brotlicommon.lib\"]"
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
