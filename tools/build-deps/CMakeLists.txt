# build-deps — CMake-native superbuild for all XER third-party libraries.
#
# Everything installs into <repo>/third_party/prefix (include/ + lib/), the
# single prefix the main project consumes through cmake/deps/deps_prefix.cmake.
#
# Dependency classes:
#   cmake-native  — ExternalProject with the XerClangCl toolchain file
#   gn/ninja      — skia, v8          (ToolchainGN.cmake)
#   configure/make — ffmpeg, icu      (ToolchainAutomake.cmake)
#
# Prerequisite: powershell -File Install.ps1   (toolchains)
# Usage:
#   cmake -S tools/build-deps -B third_party/.build-deps -G Ninja
#   cmake --build third_party/.build-deps            # everything
#   cmake --build third_party/.build-deps --target zlib

cmake_minimum_required(VERSION 3.21)
project(xer-build-deps NONE)

include(ExternalProject)

get_filename_component(XER_REPO "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(XER_PREFIX      "${XER_REPO}/third_party/prefix")
set(XER_TOOLCHAINS  "${XER_REPO}/third_party/toolchains")
set(XER_TOOLCHAIN_FILE "${XER_REPO}/cmake/toolchain/XerClangCl.cmake")

list(APPEND CMAKE_MODULE_PATH "${XER_REPO}/cmake/toolchain")
include(ToolchainGN)
include(ToolchainAutomake)

# The xwin splat dirs carry upstream version numbers that drift whenever
# xwin updates its manifest — resolve them dynamically. Install.ps1 pins
# --sdk-version, so exactly one of each is expected.
file(GLOB _xwin_msvc_dirs LIST_DIRECTORIES true
    "${XER_TOOLCHAINS}/xwin/VC/Tools/MSVC/*")
file(GLOB _xwin_sdk_dirs LIST_DIRECTORIES true
    "${XER_TOOLCHAINS}/xwin/Windows Kits/10/Include/*")
if(NOT _xwin_msvc_dirs OR NOT _xwin_sdk_dirs)
    message(FATAL_ERROR "xwin sysroot incomplete under ${XER_TOOLCHAINS}/xwin — run Install.ps1")
endif()
list(GET _xwin_msvc_dirs 0 _xwin_msvc_dir)
list(GET _xwin_sdk_dirs 0 _xwin_sdk_dir)
get_filename_component(XER_MSVC_VER "${_xwin_msvc_dir}" NAME)
get_filename_component(XER_WINSDK_VER "${_xwin_sdk_dir}" NAME)

file(MAKE_DIRECTORY "${XER_PREFIX}/include" "${XER_PREFIX}/lib")

# --- bootstrap: xer_up_expand_path ----------------------------------------
# The caller's PATH can carry literal %VAR% entries (REG_EXPAND_SZ values
# like "%SystemDrive%\..."). POSIX tools then create a literal directory
# named "%SystemDrive%" in the working dir. Build the tiny Win32
# expander first and route PATH through it once, here at configure time.
set(XER_EXPAND_PATH_EXE "${CMAKE_BINARY_DIR}/bin/xer_up_expand_path.exe")
if(NOT EXISTS "${XER_EXPAND_PATH_EXE}")
    file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    set(ENV{PATH} "${XER_TOOLCHAINS}/llvm-project/bin;$ENV{PATH}")
    execute_process(
        COMMAND "${XER_TOOLCHAINS}/llvm-project/bin/clang-cl.exe"
                /nologo /EHsc /O2 /MT /std:c++17 -fuse-ld=lld
                /winsysroot "${XER_TOOLCHAINS}/xwin"
                "/Fe${XER_EXPAND_PATH_EXE}"
                "${XER_REPO}/tools/xer_up_expand_path/xer_up_expand_path.cc"
                /link "shlwapi.lib"
        RESULT_VARIABLE _xup_rc
        OUTPUT_VARIABLE _xup_out ERROR_VARIABLE _xup_err)
    if(NOT _xup_rc EQUAL 0)
        message(WARNING
            "xer_up_expand_path bootstrap compile failed (${_xup_rc}):\n"
            "${_xup_out}${_xup_err}")
    endif()
endif()

# ksguid.lib — xwin ships ksguid.h but not the lib (it is GUID tables only,
# so the superbuild can emit it exactly like the real SDK does).
set(_ksguid_lib "${XER_TOOLCHAINS}/xwin/Windows Kits/10/lib/${XER_WINSDK_VER}/um/x64/ksguid.lib")
if(NOT EXISTS "${_ksguid_lib}")
    execute_process(
        COMMAND "${XER_TOOLCHAINS}/llvm-project/bin/clang-cl.exe"
                /nologo /MT "/winsysroot${XER_TOOLCHAINS}/xwin" /c
                "${CMAKE_CURRENT_LIST_DIR}/ksguid_stub.c"
                "/Fo${CMAKE_BINARY_DIR}/ksguid_stub.obj"
        RESULT_VARIABLE _ksg_rc
        OUTPUT_VARIABLE _ksg_out ERROR_VARIABLE _ksg_err)
    if(_ksg_rc EQUAL 0)
        execute_process(
            COMMAND "${XER_TOOLCHAINS}/llvm-project/bin/llvm-lib.exe"
                    /nologo "/OUT:${_ksguid_lib}"
                    "${CMAKE_BINARY_DIR}/ksguid_stub.obj"
            RESULT_VARIABLE _ksg_rc
            OUTPUT_VARIABLE _ksg_out ERROR_VARIABLE _ksg_err)
    endif()
    if(NOT _ksg_rc EQUAL 0)
        message(WARNING "ksguid.lib generation failed (${_ksg_rc}):\n${_ksg_out}${_ksg_err}")
    endif()
endif()

set(XER_SANITIZED_PATH "$ENV{PATH}")
if(EXISTS "${XER_EXPAND_PATH_EXE}")
    execute_process(
        COMMAND "${XER_EXPAND_PATH_EXE}" --list "$ENV{PATH}"
        OUTPUT_VARIABLE _xup_clean_path
        OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(_xup_clean_path)
        set(XER_SANITIZED_PATH "${_xup_clean_path}")
    endif()
endif()
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/ep")
file(WRITE "${CMAKE_BINARY_DIR}/ep/clean_path.txt" "${XER_SANITIZED_PATH}\n")

# Ninja + clang must be resolvable for every sub-build.
file(TO_NATIVE_PATH "${XER_TOOLCHAINS}/ninja" _ninja_dir)
file(TO_NATIVE_PATH "${XER_TOOLCHAINS}/llvm-project/bin" _llvm_bin)
set(XER_BUILD_ENV "PATH=${_ninja_dir};${_llvm_bin};${XER_SANITIZED_PATH}")

set(_ninja_exe "${XER_TOOLCHAINS}/ninja/ninja.exe")
if(NOT EXISTS "${_ninja_exe}")
    set(_ninja_exe ninja)  # hope for PATH; Install.ps1 is the supported path
endif()

# ep_cmake(<name> GIT <url> TAG <ref> [DEFINES <defs...>] [SOURCE_SUBDIR <dir>])
# One-liner for cmake-native deps: static, release, no tests, install to the
# shared prefix, clang-cl+xwin toolchain.
function(ep_cmake name)
    cmake_parse_arguments(E "NO_SUBMODULES" "TAG;SOURCE_SUBDIR" "GIT;URL;DEFINES;PATCH;GIT_SUBMODULES" ${ARGN})
    set(_subdir_args "")
    set(_configure_source "<SOURCE_DIR>")
    if(E_SOURCE_SUBDIR)
        set(_subdir_args SOURCE_SUBDIR "${E_SOURCE_SUBDIR}")
        set(_configure_source "<SOURCE_DIR>/${E_SOURCE_SUBDIR}")
    endif()
    set(_defines "")
    foreach(d IN LISTS E_DEFINES)
        list(APPEND _defines "-D${d}")
    endforeach()
    set(_defines_file "${CMAKE_BINARY_DIR}/ep/${name}-defines.cmake")
    string(REPLACE ";" "
" _defines_lines "${_defines}")
    file(WRITE "${_defines_file}" "${_defines_lines}")
    set(_submodules_args "")
    if(E_NO_SUBMODULES)
        # empty string literal = git submodule update is skipped entirely
        set(_submodules_args GIT_SUBMODULES "")
    elseif(DEFINED E_GIT_SUBMODULES)
        set(_submodules_args GIT_SUBMODULES ${E_GIT_SUBMODULES})
    endif()
    if(E_URL)
        set(_src_args URL "${E_URL}")
    else()
        # ExternalProject cannot check out arbitrary commits from a shallow clone.
        string(LENGTH "${E_TAG}" _tag_length)
        set(_shallow TRUE)
        if(_tag_length EQUAL 40 AND E_TAG MATCHES "^[0-9a-fA-F]+$")
            set(_shallow FALSE)
        endif()
        set(_src_args GIT_REPOSITORY "${E_GIT}" GIT_TAG "${E_TAG}"
            GIT_SHALLOW ${_shallow} GIT_PROGRESS TRUE ${_submodules_args})
    endif()
    ExternalProject_Add(${name}
        ${_src_args}
        ${_subdir_args}
        PREFIX "${CMAKE_BINARY_DIR}/ep/${name}"
        INSTALL_DIR "${XER_PREFIX}"
        CMAKE_GENERATOR Ninja
        CMAKE_GENERATOR_PLATFORM ""
        CONFIGURE_COMMAND "${CMAKE_COMMAND}"
            "-DNASM_DIR=${XER_TOOLCHAINS}/nasm"
            "-DPKGCONFIG_DIR=${XER_TOOLCHAINS}/pkgconfig"
            "-DNINJA_DIR=${XER_TOOLCHAINS}/ninja"
            "-DLLVM_BIN=${XER_TOOLCHAINS}/llvm-project/bin"
            "-DCMAKE_COMMAND=${CMAKE_COMMAND}"
            "-DTOOLCHAIN_FILE=${XER_TOOLCHAIN_FILE}"
            "-DINSTALL_PREFIX=${XER_PREFIX}"
            "-DNINJA_EXE=${_ninja_exe}"
            "-DXWIN_ROOT=${XER_TOOLCHAINS}/xwin"
            "-DSOURCE_DIR=${_configure_source}"
            "-DBINARY_DIR=<BINARY_DIR>"
            "-DDEFINES=${_defines_file}"
            -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpConfigure.cmake"
        BUILD_COMMAND "${CMAKE_COMMAND}"
            "-DNASM_DIR=${XER_TOOLCHAINS}/nasm"
            "-DPKGCONFIG_DIR=${XER_TOOLCHAINS}/pkgconfig"
            "-DNINJA_DIR=${XER_TOOLCHAINS}/ninja"
            "-DLLVM_BIN=${XER_TOOLCHAINS}/llvm-project/bin"
            "-DXWIN_ROOT=${XER_TOOLCHAINS}/xwin"
            "-DBINARY_DIR=<BINARY_DIR>"
            -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpBuild.cmake"
        INSTALL_COMMAND "${CMAKE_COMMAND}" --install <BINARY_DIR>
        ${E_PATCH}
        LOG_CONFIGURE TRUE LOG_BUILD TRUE LOG_INSTALL TRUE
        USES_TERMINAL_DOWNLOAD TRUE USES_TERMINAL_UPDATE TRUE
    )
endfunction()

# ep_meson(<name> GIT <url> TAG <ref> [OPTIONS <meson opts...>])
# meson-based dependency (fontconfig et al) driven through EpMeson.cmake with
# the clang-cl native file; the whole meson pipeline runs in the configure
# step, build/install steps are no-ops.
function(ep_meson name)
    cmake_parse_arguments(E "" "TAG;SOURCE_SUBDIR" "GIT;OPTIONS;PATCH" ${ARGN})
    if(E_SOURCE_SUBDIR)
        set(E_SOURCE_SUBDIR_ARG "/${E_SOURCE_SUBDIR}")
    endif()
    set(_opts_file "${CMAKE_BINARY_DIR}/ep/${name}-mesonopts.cmake")
    string(REPLACE ";" "
" _opt_lines "${E_OPTIONS}")
    file(WRITE "${_opts_file}" "${_opt_lines}")
    ExternalProject_Add(${name}
        GIT_REPOSITORY "${E_GIT}"
        GIT_TAG "${E_TAG}"
        GIT_SHALLOW TRUE
        GIT_PROGRESS TRUE
        PREFIX "${CMAKE_BINARY_DIR}/ep/${name}"
        INSTALL_DIR "${XER_PREFIX}"
        PATCH_COMMAND ${E_PATCH}
        CONFIGURE_COMMAND "${CMAKE_COMMAND}"
            "-DLLVM_BIN=${XER_TOOLCHAINS}/llvm-project/bin"
            "-DNINJA_DIR=${XER_TOOLCHAINS}/ninja"
            "-DNASM_DIR=${XER_TOOLCHAINS}/nasm"
            "-DPKGCONFIG_DIR=${XER_TOOLCHAINS}/pkgconfig"
            "-DPYTHON_DIR=${XER_TOOLCHAINS}/python/tools"
            "-DPKGCONFIG_DIR=${XER_TOOLCHAINS}/pkgconfig"
            "-DXWIN_ROOT=${XER_TOOLCHAINS}/xwin"
            "-DINSTALL_PREFIX=${XER_PREFIX}"
            "-DSOURCE_DIR=<SOURCE_DIR>${E_SOURCE_SUBDIR_ARG}"
            "-DBINARY_DIR=<BINARY_DIR>"
            "-DMESON_OPTIONS_FILE=${_opts_file}"
            -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpMeson.cmake"
        BUILD_COMMAND "${CMAKE_COMMAND}" -E echo "${name} built in configure step"
        INSTALL_COMMAND "${CMAKE_COMMAND}" -E echo "${name} installed in configure step"
        LOG_CONFIGURE TRUE
    )
endfunction()

# ep_automake(<name> GIT <url> TAG <ref> CONF <flags...>)
# configure/make dependency driven through the busybox posix shim —
# no MSYS2 anywhere. CC is clang-cl (msvc output) or clang (gnu output)
# per library; flags arrive verbatim.
set(XER_SH "${XER_TOOLCHAINS}/posix/sh.exe")
set(XER_MAKE "${XER_TOOLCHAINS}/posix/make.exe")

# cargo-c based Rust cdylib/staticlib ports (rav1e). The linker is
# overridden to lld-link and the xwin CRT/SDK libs ride -L flags so no
# MSVC installation is ever consulted.
function(ep_cargo_c name)
    cmake_parse_arguments(E "" "TAG" "GIT;CONF" ${ARGN})
    file(TO_CMAKE_PATH "${XER_PREFIX}" _prefix_fw)
    file(TO_CMAKE_PATH "${XER_TOOLCHAINS}/xwin" _xwin_fw)
    file(TO_CMAKE_PATH "${XER_TOOLCHAINS}/llvm-project/bin" _llvmbin)
    file(TO_CMAKE_PATH "${XER_TOOLCHAINS}/rust" _rust)
    file(TO_CMAKE_PATH "${XER_TOOLCHAINS}/nasm" _nasm)
    if(CMAKE_HOST_UNIX)
        set(_pathsep ":")
    else()
        set(_pathsep ";")
    endif()
    # rustflags MUST NOT ride RUSTFLAGS: cargo whitespace-splits the env var
    # and the space in 'Windows Kits' shatters the -L paths. The array form
    # of .cargo/config.toml keeps every element a single argv item.
    set(_cargosh "${CMAKE_BINARY_DIR}/ep/${name}-cargo.sh")
    file(WRITE "${_cargosh}"
        "#!/bin/sh
"
        "export CARGO_HOME='${_rust}/cargo'
"
        "export RUSTUP_HOME='${_rust}/rustup'
"
        "export PATH='${_rust}/cargo/bin${_pathsep}${_llvmbin}${_pathsep}${_nasm}${_pathsep}$ENV{PATH}'
"
        "export CARGO_NET_GIT_FETCH_WITH_CLI=true
"
        # the cc crate picks the archiver CLI by executable NAME: only a
        # literal lib.exe gets MSVC-style args (llvm-lib misdetected as gnu
        # ar). Stage a lib.exe copy of llvm-lib and put it first on PATH.
        "mkdir -p .xer-arshim
"
        "cp '${_llvmbin}/llvm-lib' .xer-arshim/lib.exe 2>/dev/null || cp '${_llvmbin}/llvm-lib.exe' .xer-arshim/lib.exe
"
        "export PATH=\"$(pwd)/.xer-arshim${_pathsep}$PATH\"
"
        "cd \"$1\" || exit 1
"
        "mkdir -p .cargo
"
        "cat > .cargo/config.toml <<'XEREOF'
"
        "[target.x86_64-pc-windows-msvc]
"
        "rustflags = [
"
        "  \"-C\", \"linker=lld-link\",
"
        "  \"-L\", \"native=${_xwin_fw}/VC/Tools/MSVC/${XER_MSVC_VER}/lib/x64\",
"
        "  \"-L\", \"native=${_xwin_fw}/Windows Kits/10/lib/${XER_WINSDK_VER}/ucrt/x64\",
"
        "  \"-L\", \"native=${_xwin_fw}/Windows Kits/10/lib/${XER_WINSDK_VER}/um/x64\",
"
        "  \"-L\", \"native=${_prefix_fw}/lib\",
"
        "]
"
        "XEREOF
"
        "exec cargo cinstall --release \
"
        "  --target x86_64-pc-windows-msvc \
"
        "  --prefix '${_prefix_fw}' --libdir '${_prefix_fw}/lib' \
"
        "  --includedir '${_prefix_fw}/include' \
"
        "  --library-type staticlib ${E_CONF}
"
    )
    if(CMAKE_HOST_UNIX)
        set(_sh sh)
    else()
        set(_sh "${XER_TOOLCHAINS}/posix/sh.exe")
    endif()
    ExternalProject_Add(${name}
        GIT_REPOSITORY "${E_GIT}"
        GIT_TAG "${E_TAG}"
        GIT_SHALLOW TRUE
        GIT_PROGRESS TRUE
        CONFIGURE_COMMAND ""
        BUILD_COMMAND ""
        INSTALL_COMMAND "${_sh}" "${_cargosh}" "<SOURCE_DIR>"
    )
endfunction()

function(ep_automake name)
    file(MAKE_DIRECTORY "C:/tmp")
    cmake_parse_arguments(E "FULL_CLONE" "TAG;MAKE;JOBS;URL;URL_HASH" "GIT;DIR;CONF;PATCH;ENV;PATH_PREPEND" ${ARGN})
    if(E_FULL_CLONE)
        set(_shallow FALSE)
    else()
        set(_shallow TRUE)
    endif()
    file(TO_CMAKE_PATH "${XER_TOOLCHAINS}/posix" _posix)
    file(TO_CMAKE_PATH "${XER_TOOLCHAINS}/llvm-project/bin" _llvmbin)
    file(TO_CMAKE_PATH "${XER_TOOLCHAINS}/nasm" _nasm)
    file(TO_CMAKE_PATH "${XER_TOOLCHAINS}/pkgconfig" _pkgconf_dir)
    file(TO_CMAKE_PATH "${XER_TOOLCHAINS}/cuda/bin" _cuda_bin)
    file(TO_CMAKE_PATH "${XER_TOOLCHAINS}/cuda/lib/x64" _cuda_lib)
    file(TO_CMAKE_PATH "${XER_TOOLCHAINS}/xwin" _xwin_fw)
    file(TO_CMAKE_PATH "${XER_TOOLCHAINS}/pkgconfig/pkg-config.exe" _pkgconf_fw)
    file(TO_CMAKE_PATH "${XER_PREFIX}" _prefix_fw)
    # configure scripts probe toolchains by executing them; clang-cl needs
    # llvm/bin on PATH for lld-link, busybox applets cover sed/awk/grep/...
    set(_env
        "PATH=${_posix};${_llvmbin};$ENV{PATH}"
        "CC=clang-cl"
        "AR=llvm-lib"
        "LD=lld-link"
        "CFLAGS=/winsysroot ${_xwin_fw} /MT"
        "CXXFLAGS=/winsysroot ${_xwin_fw} /MT"
    )
    string(REPLACE ";" "
" _env_lines "${_env}")
    # write per-dep env as a posix-shell export script the configure/make
    # steps source — quoting Windows paths inline is a losing game.
    set(_path_prepend "")
    foreach(_pp IN LISTS E_PATH_PREPEND)
        file(TO_CMAKE_PATH "${_pp}" _pp_fw)
        string(APPEND _path_prepend "${_pp_fw};")
    endforeach()
    if(CMAKE_HOST_UNIX)
        set(_pathsep ":")
        set(_sysdir "")
    else()
        set(_pathsep ";")
        set(_sysdir ";C:/Windows/System32")
    endif()
    # pkg-config-lite is a native win32 binary — its search-path list
    # separator is ';' regardless of the posix shell driving it.
    if(CMAKE_HOST_WIN32)
        set(_pcpathsep ";")
    else()
        set(_pcpathsep ":")
    endif()
    string(REPLACE ";" "${_pathsep}" _path_prepend_h "${_path_prepend}")
    if(CMAKE_HOST_UNIX)
        set(_pathtail "${_pathsep}$ENV{PATH}")
    else()
        set(_pathtail "")
    endif()
    set(_envsh "${CMAKE_BINARY_DIR}/ep/${name}-env.sh")
    file(WRITE "${_envsh}"
        "export PATH='${_path_prepend_h}${_posix}${_pathsep}${_llvmbin}${_pathsep}${_nasm}${_pathsep}${_pkgconf_dir}${_pathsep}${_cuda_bin}${_sysdir}${_pathtail}'
"
        "export CC=clang-cl
"
        "export CXX=clang-cl
"
        "export AR=llvm-lib
"
        "export LD=lld-link
"
        "export CFLAGS='/winsysroot ${_xwin_fw} /MT -fuse-ld=lld'
"
        "export CXXFLAGS='/winsysroot ${_xwin_fw} /MT -fuse-ld=lld'
"
        "export PKG_CONFIG='${_pkgconf_fw}'
"
        "export LIB='${_prefix_fw}/lib;${_cuda_lib};${_xwin_fw}/VC/Tools/MSVC/${XER_MSVC_VER}/lib/x64;${_xwin_fw}/Windows Kits/10/lib/${XER_WINSDK_VER}/ucrt/x64;${_xwin_fw}/Windows Kits/10/lib/${XER_WINSDK_VER}/um/x64'
"
        "export INCLUDE='${_prefix_fw}/include;${_xwin_fw}/VC/Tools/MSVC/${XER_MSVC_VER}/include;${_xwin_fw}/Windows Kits/10/include/${XER_WINSDK_VER}/ucrt;${_xwin_fw}/Windows Kits/10/include/${XER_WINSDK_VER}/um;${_xwin_fw}/Windows Kits/10/include/${XER_WINSDK_VER}/shared;${_xwin_fw}/Windows Kits/10/include/${XER_WINSDK_VER}/winrt'
"
        "export PKG_CONFIG_PATH='${_prefix_fw}/lib/pkgconfig${_pcpathsep}${_prefix_fw}/share/pkgconfig'
"
        "export PKG_CONFIG_LIBDIR='${_prefix_fw}/lib/pkgconfig${_pcpathsep}${_prefix_fw}/share/pkgconfig'
"
    )
    foreach(_ev IN LISTS E_ENV)
        file(APPEND "${_envsh}" "export ${_ev}
"
        )
    endforeach()
    if(E_MAKE)
        set(_make "${E_MAKE}")
    else()
        set(_make "${XER_MAKE}")
    endif()
    if(E_JOBS)
        set(_jobs "${E_JOBS}")
    else()
        set(_jobs 4)
    endif()
    if(E_URL)
        set(_download URL "${E_URL}")
        if(E_URL_HASH)
            list(APPEND _download URL_HASH "SHA256=${E_URL_HASH}")
        endif()
    else()
        set(_download
            GIT_REPOSITORY "${E_GIT}"
            GIT_TAG "${E_TAG}"
            GIT_SHALLOW ${_shallow}
            GIT_PROGRESS TRUE)
    endif()
    string(REPLACE ";" " " _conf "${E_CONF}")
    set(_cfg "${CMAKE_BINARY_DIR}/ep/${name}-configure.sh")
    file(WRITE "${_cfg}"
        "#!/bin/sh
"
        ". '${_envsh}'
"
        "cd \"$1/${E_DIR}\" || exit 1
"
        "exec ./configure --prefix=${_prefix_fw} ${_conf}
"
    )
    ExternalProject_Add(${name}
        ${_download}
        PREFIX "${CMAKE_BINARY_DIR}/ep/${name}"
        INSTALL_DIR "${XER_PREFIX}"
        PATCH_COMMAND ${E_PATCH}
        CONFIGURE_COMMAND "${XER_SH}" "${_cfg}" <SOURCE_DIR>
        BUILD_COMMAND "${XER_SH}" -c ". '${_envsh}' && cd <SOURCE_DIR>/${E_DIR} && exec '${_make}' -j${_jobs}"
        INSTALL_COMMAND "${XER_SH}" -c ". '${_envsh}' && cd <SOURCE_DIR>/${E_DIR} && exec '${_make}' install"
        LOG_CONFIGURE TRUE LOG_BUILD TRUE LOG_INSTALL TRUE
        USES_TERMINAL_DOWNLOAD TRUE USES_TERMINAL_UPDATE TRUE
        BUILD_IN_SOURCE TRUE
    )
endfunction()

# ffmpeg — autotools with native msvc support. Static split av* archives,
# no programs/tests/docs; system codec libraries from the prefix.

# ---------------------------------------------------------------------------
# Base libraries — everything else depends on these. Order matters only for
# the deps that consume each other; ExternalProject DEPENDS wires that.
# ---------------------------------------------------------------------------

ep_cmake(zlib
    GIT https://github.com/madler/zlib.git
    TAG v1.3.1
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/zconf.h.cmakein" "-DMATCH=#ifdef HAVE_UNISTD_H" "-DREPLACE=#if HAVE_UNISTD_H" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
)

ep_cmake(fmt
    GIT https://github.com/fmtlib/fmt.git
    TAG 11.2.0
    DEFINES FMT_DOC=OFF FMT_TEST=OFF
)

ep_cmake(jsoncpp
    GIT https://github.com/open-source-parsers/jsoncpp.git
    TAG 1.9.6
    DEFINES JSONCPP_WITH_TESTS=OFF JSONCPP_WITH_POST_BUILD_UNITTEST=OFF
            JSONCPP_WITH_PKGCONFIG_SUPPORT=OFF
)

ep_cmake(libpng
    GIT https://github.com/pnggroup/libpng.git
    TAG v1.6.47
    # upstream generates .pc only when WIN32 is false but installs them when
    # the HOST is non-Windows — the gates disagree on posix cross hosts.
    # The superbuild synthesizes libpng.pc itself regardless.
    DEFINES PNG_TESTS=OFF PNG_SHARED=OFF "ZLIB_ROOT=${XER_PREFIX}"
            SKIP_INSTALL_FILES=ON
    # zlib ships first — png configure probes it
)
ExternalProject_Add_StepDependencies(libpng configure zlib)

ep_cmake(libjpeg-turbo
    GIT https://github.com/libjpeg-turbo/libjpeg-turbo.git
    TAG 3.1.1
    DEFINES ENABLE_SHARED=OFF WITH_SIMD=ON
)
# FindJPEG and downstream configure probes look for jpeg/libjpeg, while
# the static-only install emits jpeg-static.lib. Publish the alias after
# install — configure-time copying cannot work in a cold prefix.
ExternalProject_Add_Step(libjpeg-turbo libalias
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${XER_PREFIX}/lib/jpeg-static.lib" "${XER_PREFIX}/lib/libjpeg.lib"
    DEPENDEES install)

# pkg-config metadata across the image chain advertises -lz — publish the
# z.lib alias so linkers resolve the static-only zlibstatic.lib install.
ExternalProject_Add_Step(zlib libalias
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${XER_PREFIX}/lib/zlibstatic.lib" "${XER_PREFIX}/lib/z.lib"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${XER_PREFIX}/lib/zlibstatic.lib" "${XER_PREFIX}/lib/zlib.lib"
    DEPENDEES install)

ep_cmake(zstd
    GIT https://github.com/facebook/zstd.git
    TAG v1.5.7
    SOURCE_SUBDIR build/cmake
    DEFINES ZSTD_BUILD_SHARED=OFF ZSTD_BUILD_PROGRAMS=OFF ZSTD_BUILD_TESTS=OFF
)
# MSVC packaging names the static archive zstd_static.lib, while several
# configure probes (notably libarchive) search only zstd/libzstd.
ExternalProject_Add_Step(zstd libalias
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${XER_PREFIX}/lib/zstd_static.lib" "${XER_PREFIX}/lib/zstd.lib"
    DEPENDEES install)

ep_cmake(lz4
    GIT https://github.com/lz4/lz4.git
    TAG v1.10.0
    SOURCE_SUBDIR build/cmake
    DEFINES LZ4_BUILD_CLI=OFF LZ4_BUILD_LEGACY_LZ4C=OFF BUILD_SHARED_LIBS=OFF
)

ep_cmake(abseil
    GIT https://github.com/abseil/abseil-cpp.git
    TAG 20250127.1
    DEFINES ABSL_BUILD_TESTING=OFF ABSL_PROPAGATE_CXX_STD=ON
            "ABSL_MSVC_STATIC_RUNTIME=ON"
)

ep_cmake(libuv
    GIT https://github.com/libuv/libuv.git
    TAG v1.51.0
    DEFINES LIBUV_BUILD_TESTS=OFF LIBUV_BUILD_BENCH=OFF BUILD_TESTING=OFF
)

ep_cmake(brotli
    GIT https://github.com/google/brotli.git
    TAG v1.1.0
    DEFINES BROTLI_DISABLE_TESTS=ON BROTLI_SHARED_LIBS=OFF
)

ep_cmake(xz
    GIT https://github.com/tukaani-project/xz.git
    TAG v5.8.1
    DEFINES BUILD_SHARED_LIBS=OFF XZ_TOOL_XZ=OFF XZ_TOOL_XZDEC=OFF
            XZ_TOOL_LZMADEC=OFF XZ_TOOL_LZMAINFO=OFF XZ_TEST=OFF
)

ep_cmake(expat
    GIT https://github.com/libexpat/libexpat.git
    TAG R_2_7_1
    SOURCE_SUBDIR expat
    DEFINES EXPAT_BUILD_TESTS=OFF EXPAT_BUILD_EXAMPLES=OFF
            EXPAT_BUILD_TOOLS=OFF EXPAT_SHARED_LIBS=OFF
)
# expat's cmake install ships no .pc file — meson consumers (fontconfig)
# probe pkg-config first, so synthesize one. expat names its MSVC static lib
# libexpatMD regardless of the actual CRT flavor selected by the toolchain.
file(WRITE "${XER_PREFIX}/lib/pkgconfig/expat.pc"
"prefix=${XER_PREFIX}
exec_prefix=\${prefix}
libdir=\${exec_prefix}/lib
includedir=\${prefix}/include
Name: expat
Description: XML parser library
Version: 2.7.1
Libs: -L\${libdir} -llibexpatMD
Cflags: -I\${includedir} -DXML_STATIC
")
# expat.lib alias — MSVC consumers (FindEXPAT, libarchive dep scan) look
# for expat/libexpat names, neither matches libexpatMD.
ExternalProject_Add_Step(expat libalias
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${XER_PREFIX}/lib/libexpatMD.lib" "${XER_PREFIX}/lib/expat.lib"
    DEPENDEES install)

# m.lib stub — pkg-config --static pulls Libs.private "-lm" entries
# (harfbuzz et al); MSVC has no separate libm, its math is inside the CRT.
# An empty archive satisfies the -l lookups harmlessly.
if(NOT EXISTS "${XER_PREFIX}/lib/m.lib")
    execute_process(
        COMMAND "${XER_TOOLCHAINS}/llvm-project/bin/llvm-lib.exe" /llvmlibempty
                "/out:${XER_PREFIX}/lib/m.lib")
endif()

ep_cmake(libxml2
    GIT https://github.com/GNOME/libxml2.git
    TAG v2.13.8
    DEFINES LIBXML2_WITH_TESTS=OFF LIBXML2_WITH_PROGRAMS=OFF
            LIBXML2_WITH_PYTHON=OFF LIBXML2_WITH_LZMA=ON "CMAKE_PREFIX_PATH=${XER_PREFIX}" LIBXML2_WITH_ZLIB=ON LIBXML2_WITH_ICONV=OFF
            "ZLIB_ROOT=${XER_PREFIX}" "CMAKE_C_FLAGS=/winsysroot ${XER_TOOLCHAINS}/xwin /MT -DLZMA_API_STATIC"
            "CMAKE_CXX_FLAGS=/winsysroot ${XER_TOOLCHAINS}/xwin /MT -DLZMA_API_STATIC"
)
# libxml2 installs its static archive as libxml2s.lib while libxml-2.0.pc
# advertises -lxml2 — publish the xml2.lib alias so linkers resolve it.
ExternalProject_Add_Step(libxml2 libalias
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${XER_PREFIX}/lib/libxml2s.lib" "${XER_PREFIX}/lib/xml2.lib"
    DEPENDEES install)
ExternalProject_Add_StepDependencies(libxml2 configure zlib xz)

ep_cmake(libwebp
    GIT https://github.com/webmproject/libwebp.git
    TAG v1.6.0
    DEFINES WEBP_BUILD_ANIM_UTILS=OFF WEBP_BUILD_CWEBP=OFF WEBP_BUILD_DWEBP=OFF
            WEBP_BUILD_GIF2WEBP=OFF WEBP_BUILD_IMG2WEBP=OFF WEBP_BUILD_VWEBP=OFF
            WEBP_BUILD_WEBPINFO=OFF WEBP_BUILD_WEBPMUX=OFF WEBP_BUILD_EXTRAS=OFF
            WEBP_BUILD_LIBWEBPMUX=ON
)
ExternalProject_Add_StepDependencies(libwebp configure libpng libjpeg-turbo)

ep_cmake(libtiff
    GIT https://gitlab.com/libtiff/libtiff.git
    TAG v4.7.0
    DEFINES tiff-tests=OFF tiff-tools=OFF tiff-contrib=OFF BUILD_SHARED_LIBS=OFF CMAKE_POLICY_VERSION_MINIMUM=3.5 lzma-static=ON "CMAKE_C_FLAGS=/winsysroot ${XER_TOOLCHAINS}/xwin /MT -DLZMA_API_STATIC" "CMAKE_CXX_FLAGS=/winsysroot ${XER_TOOLCHAINS}/xwin /MT -DLZMA_API_STATIC"
            "ZLIB_ROOT=${XER_PREFIX}"
)
ExternalProject_Add_StepDependencies(libtiff configure zlib libjpeg-turbo zstd xz)

ep_cmake(openexr
    GIT https://github.com/AcademySoftwareFoundation/openexr.git
    TAG v3.3.3
    DEFINES BUILD_TESTING=OFF OPENEXR_BUILD_TOOLS=OFF OPENEXR_BUILD_EXAMPLES=OFF
            BUILD_SHARED_LIBS=OFF OPENEXR_BUILD_PYTHON=OFF
            "CMAKE_C_FLAGS=/winsysroot ${XER_TOOLCHAINS}/xwin /MT /arch:AVX2" "CMAKE_CXX_FLAGS=/winsysroot ${XER_TOOLCHAINS}/xwin /MT /arch:AVX2"
)
# prefers the prefix libdeflate; unordered it FetchContent-clones its own
ExternalProject_Add_StepDependencies(openexr configure libdeflate)

ep_cmake(freetype
    GIT https://github.com/freetype/freetype.git
    TAG VER-2-13-3
    DEFINES FT_DISABLE_ZLIB=FALSE FT_REQUIRE_ZLIB=ON FT_REQUIRE_PNG=ON
            FT_REQUIRE_BZIP2=ON FT_DISABLE_HARFBUZZ=TRUE FT_REQUIRE_BROTLI=ON "BROTLI_ROOT=${XER_PREFIX}"
            "ZLIB_ROOT=${XER_PREFIX}" "PNG_ROOT=${XER_PREFIX}"
)
ExternalProject_Add_StepDependencies(freetype configure zlib libpng brotli bzip2)

ep_cmake(x265
    GIT https://bitbucket.org/multicoreware/x265_git.git
    TAG 4.1
    SOURCE_SUBDIR source
    DEFINES ENABLE_SHARED=OFF ENABLE_CLI=OFF ENABLE_TESTS=OFF CMAKE_POLICY_VERSION_MINIMUM=3.5 "NASM_EXECUTABLE=${XER_TOOLCHAINS}/nasm/nasm.exe"
    PATCH PATCH_COMMAND "${XER_TOOLCHAINS}/posix/sed.exe" -i -e "/cmake_policy(SET CMP0025 OLD)/d" -e "/cmake_policy(SET CMP0054 OLD)/d" "<SOURCE_DIR>/source/CMakeLists.txt"
)
# x265 installs its static archive as x265-static.lib while its own .pc
# advertises -lx265 — publish the x265.lib alias so linkers resolve it.
ExternalProject_Add_Step(x265 libalias
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${XER_PREFIX}/lib/x265-static.lib" "${XER_PREFIX}/lib/x265.lib"
    DEPENDEES install)


# --- codec/system libraries consumed by ffmpeg, skia and the project ---

ep_cmake(libzmq
    GIT https://github.com/zeromq/libzmq.git
    TAG v4.3.5
    DEFINES BUILD_TESTS=OFF WITH_PERF_TOOL=OFF ENABLE_CPACK=OFF
            BUILD_SHARED=OFF BUILD_STATIC=ON ZMQ_BUILD_TESTS=OFF
            CMAKE_POLICY_VERSION_MINIMUM=3.5
)

ep_cmake(opus
    GIT https://github.com/xiph/opus.git
    TAG v1.5.2
    DEFINES OPUS_BUILD_PROGRAMS=OFF OPUS_BUILD_TESTING=OFF CMAKE_POLICY_VERSION_MINIMUM=3.5 "CMAKE_C_FLAGS=/winsysroot ${XER_TOOLCHAINS}/xwin /MT /arch:AVX2"
)

ep_cmake(libogg
    GIT https://github.com/xiph/ogg.git
    TAG v1.3.6
    DEFINES BUILD_TESTING=OFF INSTALL_DOCS=OFF CMAKE_POLICY_VERSION_MINIMUM=3.5
)

ep_cmake(libvorbis
    GIT https://github.com/xiph/vorbis.git
    TAG v1.3.7
    DEFINES BUILD_TESTING=OFF CMAKE_POLICY_VERSION_MINIMUM=3.5
)
ExternalProject_Add_StepDependencies(libvorbis configure libogg)

# x264 — hand-written cmake build (cmake/deps/x264 overlaid onto the
# upstream tree): static 8+10-bit libx264 with nasm assembly, no posix shell.
ep_cmake(x264
    GIT https://code.videolan.org/videolan/x264.git
    TAG 0480cb05fa188d37ae87e8f4fd8f1aea3711f7ee
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" -E copy
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/x264/CMakeLists.txt"
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/x264/config.h"
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/x264/x264_config.h"
            "<SOURCE_DIR>/"
    DEFINES "NASM_EXECUTABLE=${XER_TOOLCHAINS}/nasm/nasm.exe"
)

# libyuv — chromium SIMD YUV<->RGB conversion (cmake/deps/libyuv
# overlaid: upstream ships no install rules we can rely on).
ep_cmake(libyuv
    GIT https://chromium.googlesource.com/libyuv/libyuv
    TAG 879502a1f266049bb75e95220979be2d49ce9dda
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" -E copy
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/libyuv/CMakeLists.txt"
            "<SOURCE_DIR>/"
)

# lame — hand-written cmake build (cmake/deps/lame overlaid): static
# libmp3lame, no autoconf/libtool anywhere.
ep_cmake(lame
    GIT https://github.com/lameproject/lame.git
    TAG 1f5cc9487284d5950343aa5d4f70de433468070a
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" -E copy
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/lame/CMakeLists.txt"
            "<SOURCE_DIR>/"
)

# mpg123 — static mp3 decode, pulls in with lame (XER_MPG123_LIBRARY).
# The release tarball ships the autotools-free ports/cmake build.
ep_cmake(mpg123
    URL https://www.mpg123.de/download/mpg123-1.32.7.tar.bz2
    SOURCE_SUBDIR ports/cmake
    DEFINES BUILD_LIBOUT123=OFF BUILD_PROGRAMS=OFF WITH_AUDIO=OFF
)

# yaml-cpp — manifest parsing for tools/video_editor (yaml-cpp::yaml-cpp
# comes from the upstream yaml-cpp-config.cmake export).
ep_cmake(yaml-cpp
    GIT https://github.com/jbeder/yaml-cpp.git
    TAG 0.8.0
    DEFINES YAML_CPP_BUILD_TESTS=OFF YAML_CPP_BUILD_TOOLS=OFF
            YAML_CPP_BUILD_CONTRIB=OFF YAML_BUILD_SHARED_LIBS=OFF
            YAML_CPP_INSTALL=ON CMAKE_POLICY_VERSION_MINIMUM=3.5
)

# --- wave 4: imaging/media/infrastructure libraries ---

ep_cmake(libdeflate
    GIT https://github.com/ebiggers/libdeflate.git
    TAG v1.24
    DEFINES LIBDEFLATE_BUILD_SHARED_LIB=OFF LIBDEFLATE_BUILD_GZIP=OFF
            LIBDEFLATE_BUILD_TESTS=OFF
)

ep_cmake(openjpeg
    GIT https://github.com/uclouvain/openjpeg.git
    TAG v2.5.3
    DEFINES BUILD_CODEC=OFF BUILD_TESTING=OFF BUILD_SHARED_LIBS=OFF
            CMAKE_POLICY_VERSION_MINIMUM=3.5
     PATCH PATCH_COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/CMakeLists.txt" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/openjpeg/cpack_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/openjpeg/cpack_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
)
ExternalProject_Add_StepDependencies(openjpeg configure zlib libpng libtiff)

ep_cmake(openjph
    GIT https://github.com/aous72/OpenJPH.git
    TAG 0.21.4
    DEFINES "CMAKE_CXX_FLAGS=/winsysroot ${XER_TOOLCHAINS}/xwin /MT /EHsc -mssse3 -mavx2" OJPH_ENABLE_INTEL_SIMD=ON BUILD_TESTING=OFF OJPH_ENABLE_TIFF_SUPPORT=OFF OJPH_BUILD_EXECUTABLES=OFF
)

ep_cmake(fftw3
    URL https://www.fftw.org/fftw-3.3.10.tar.gz
    DEFINES BUILD_TESTS=OFF DISABLE_FORTRAN=ON ENABLE_AVX2=ON ENABLE_FLOAT=ON CMAKE_POLICY_VERSION_MINIMUM=3.5
    PATCH PATCH_COMMAND "${XER_TOOLCHAINS}/posix/sed.exe" -i -e "s/target_compile_definitions (\${fftw3_lib} PRIVATE .bigobj)/target_compile_options(\${fftw3_lib} PRIVATE -bigobj)/" "<SOURCE_DIR>/CMakeLists.txt"
)


# assimp — 3D model import for XER_ContentModel3D / ContentFormatConv
ep_cmake(assimp
    GIT https://github.com/assimp/assimp.git
    TAG v5.4.3
    DEFINES ASSIMP_BUILD_TESTS=OFF ASSIMP_BUILD_ASSIMP_TOOLS=OFF
            ASSIMP_BUILD_SAMPLES=OFF ASSIMP_BUILD_ZLIB=OFF
            ASSIMP_WARNINGS_AS_ERRORS=OFF BUILD_SHARED_LIBS=OFF
            ASSIMP_HUNTER_ENABLED=OFF
            "CMAKE_PREFIX_PATH=${XER_PREFIX}" "ZLIB_ROOT=${XER_PREFIX}"
    # llvm-rc rejects the non-ASCII © that VER_COPYRIGHT_STR expands to
    PATCH PATCH_COMMAND "${XER_TOOLCHAINS}/posix/sed.exe" -i
            "s/\\\\xA9/(C)/g" "<SOURCE_DIR>/include/assimp/revision.h.in"
)
ExternalProject_Add_StepDependencies(assimp configure zlib pugixml)
# assimp picks up the prefix pugixml headers (its contrib copy relies on
# PUGIXML_HEADER_ONLY, which prefix/pugiconfig.hpp does not define), so
# objects reference the external pugixml lib — append it to the target.
ExternalProject_Add_Step(assimp fix_config
    COMMAND "${CMAKE_COMMAND}"
        "-DCONF=${XER_PREFIX}/lib/cmake/assimp-5.4/assimpConfig.cmake"
        -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpAssimpFixConfig.cmake"
    DEPENDEES install
    ALWAYS TRUE)

# vst3sdk — Steinberg VST3 host/plugin SDK (cmake-native)
ep_cmake(vst3sdk
    GIT https://github.com/steinbergmedia/vst3sdk.git
    TAG v3.8.0_build_66
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" "-DSDK_DIR=<SOURCE_DIR>"
            -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpVst3Install.cmake"
    GIT_SUBMODULES base cmake pluginterfaces public.sdk
    DEFINES SMTG_ENABLE_VST3_PLUGIN_EXAMPLES=OFF SMTG_ENABLE_VST3_HOSTING_EXAMPLES=OFF
            SMTG_BUILD_SHARED_LIBS=OFF SMTG_ENABLE_VSTGUI_SUPPORT=OFF
            SMTG_USE_STATIC_CRT=ON SMTG_RUN_VST_VALIDATOR=OFF
            # ep builds are native cmake invocations — no CMAKE_SYSTEM_NAME —
            # so platform detection keys off the host and picks module_linux
            # on a linux build VM. The target is always windows here.
            "CMAKE_SYSTEM_NAME=Windows"
)

# libvpl — Intel oneVPL video processing API dispatcher
ep_cmake(libvpl
    GIT https://github.com/intel/libvpl.git
    TAG v2.15.0
    # InstallRequiredSystemLibraries probes windows-only host facts; it
    # exists for installer packaging we never use.
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/CMakeLists.txt" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/libvpl/irst_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/libvpl/irst_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/libvpl/CMakeLists.txt" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/libvpl/mingwlibs_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/libvpl/mingwlibs_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
    DEFINES BUILD_SHARED_LIBS=OFF VPL_BUILD_EXAMPLES=OFF
)

# --- wave 5: skia dependency set ------------------------------------------

# bzip2 — hand-written cmake overlay (upstream ships no cmake)
ep_cmake(bzip2
    GIT https://github.com/libarchive/bzip2.git
    TAG bzip2-1.0.8
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" -E copy
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/bzip2/CMakeLists.txt"
            "<SOURCE_DIR>/"
)

# harfbuzz — text shaping for skia (cmake build upstream)
ep_cmake(harfbuzz
    GIT https://github.com/harfbuzz/harfbuzz.git
    TAG 10.1.0
    DEFINES HB_BUILD_TESTS=OFF HB_BUILD_UTILS=OFF HB_BUILD_SUBSET=ON
            HB_HAVE_FREETYPE=ON HB_HAVE_GLIB=OFF HB_BUILD_SHARED_LIBS=OFF
            "CMAKE_PREFIX_PATH=${XER_PREFIX}"
            "CMAKE_C_FLAGS=/winsysroot ${XER_TOOLCHAINS}/xwin /MT -DHB_NO_PRAGMA_GCC_DIAGNOSTIC_ERROR"
            "CMAKE_CXX_FLAGS=/winsysroot ${XER_TOOLCHAINS}/xwin /MT -DHB_NO_PRAGMA_GCC_DIAGNOSTIC_ERROR"
)
ExternalProject_Add_StepDependencies(harfbuzz configure freetype zlib libpng bzip2)
# harfbuzz-subset statically re-compiles a few core objects that harfbuzz.lib
# already carries (cff1/cff2 tables, hb-number, hb-static); drop those
# members from the subset archive so linking both libs is not an ODR clash.
ExternalProject_Add_Step(harfbuzz subset-dedup
    COMMAND "${XER_TOOLCHAINS}/llvm-project/bin/llvm-ar.exe" d
        "${XER_PREFIX}/lib/harfbuzz-subset.lib"
        "CMakeFiles\\harfbuzz-subset.dir\\src\\hb-ot-cff2-table.cc.obj"
        "CMakeFiles\\harfbuzz-subset.dir\\src\\hb-ot-cff1-table.cc.obj"
        "CMakeFiles\\harfbuzz-subset.dir\\src\\hb-number.cc.obj"
        "CMakeFiles\\harfbuzz-subset.dir\\src\\hb-static.cc.obj"
    DEPENDEES install
    WORKING_DIRECTORY "${XER_PREFIX}/lib")

# vulkan-headers + utility libraries — skia vulkan backend
ep_cmake(vulkan-headers
    GIT https://github.com/KhronosGroup/Vulkan-Headers.git
    TAG v1.4.303
)

ep_cmake(vulkan-utility-libraries
    GIT https://github.com/KhronosGroup/Vulkan-Utility-Libraries.git
    TAG v1.4.303
    DEFINES VUL_MOCK_ANDROID=OFF BUILD_TESTS=OFF
)
ExternalProject_Add_StepDependencies(vulkan-utility-libraries configure vulkan-headers)

ep_cmake(vulkan-loader
    GIT https://github.com/KhronosGroup/Vulkan-Loader.git
    TAG v1.4.303
    DEFINES BUILD_TESTS=OFF BUILD_WSI_XCB_SUPPORT=OFF
            BUILD_WSI_XLIB_SUPPORT=OFF BUILD_WSI_WAYLAND_SUPPORT=OFF
            CMAKE_POLICY_VERSION_MINIMUM=3.5
)
ExternalProject_Add_StepDependencies(vulkan-loader configure
    vulkan-headers vulkan-utility-libraries)

# dlfcn-win32 — dlopen shim for windows plugins
ep_cmake(dlfcn-win32
    GIT https://github.com/dlfcn-win32/dlfcn-win32.git
    TAG v1.4.1
    DEFINES BUILD_TESTING=OFF CMAKE_POLICY_VERSION_MINIMUM=3.5
)

# libaom — avif/heif codec backend (cmake-native, heavy)
ep_cmake(libaom
    GIT https://aomedia.googlesource.com/aom
    TAG v3.12.0
    DEFINES ENABLE_TESTS=0 ENABLE_DOCS=0 ENABLE_EXAMPLES=0 ENABLE_TOOLS=0
            CONFIG_AV1_ENCODER=1 CONFIG_AV1_DECODER=1 ENABLE_NASM=1
            "PERL_EXECUTABLE=${XER_TOOLCHAINS}/perl/perl/bin/perl.exe"
            "CMAKE_ASM_NASM_COMPILER=${XER_TOOLCHAINS}/nasm/nasm.exe"
)

# libavif — avif image codec for skia
ep_cmake(libavif
    GIT https://github.com/AOMediaCodec/libavif.git
    TAG v1.2.0
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" -E copy
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/libavif/merge_static_libs.cmake"
            "<SOURCE_DIR>/cmake/Modules/"
    DEFINES AVIF_CODEC_AOM=ON AVIF_LIBYUV=OFF AVIF_CODEC_DAV1D=OFF AVIF_BUILD_TESTS=OFF
            AVIF_BUILD_APPS=OFF AVIF_BUILD_SHARED_LIBS=OFF
            "CMAKE_PREFIX_PATH=${XER_PREFIX}"
)
ExternalProject_Add_StepDependencies(libavif configure libaom)

# dirent / egl-registry — header-only, staged by copy into the prefix
add_custom_target(dirent-headers ALL
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${XER_PREFIX}/include"
)
# (dirent/egl-registry copies land with their clone entries below)
ep_cmake(dirent
    GIT https://github.com/tronkko/dirent.git
    TAG 1.23.2
    DEFINES DIRENT_BUILD_TESTS=OFF CMAKE_POLICY_VERSION_MINIMUM=3.5
)

# egl-registry — pure header registry, no build system upstream:
# download the snapshot tarball and copy the egl+khr headers into the prefix.
add_custom_target(egl-registry ALL
    COMMAND "${CMAKE_COMMAND}"
        -DURL=https://github.com/KhronosGroup/EGL-Registry/archive/refs/heads/main.tar.gz
        -DKIND=egl
        -DPREFIX="${XER_PREFIX}"
        -DWORK="${CMAKE_BINARY_DIR}/eglreg"
        -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/FetchHeaders.cmake"
    COMMENT "Staging EGL-Registry headers"
)

# directx-dxc — DXC shader compiler: prebuilt release binaries (building
# dxc from source is an llvm-sized build with no benefit for skia use)
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/dxc")
add_custom_target(directx-dxc ALL
    COMMAND "${CMAKE_COMMAND}"
        -DURL=https://github.com/microsoft/DirectXShaderCompiler/releases/download/v1.8.2407/dxc_2024_07_31.zip
        -DDEST="${CMAKE_BINARY_DIR}/dxc"
        -DPREFIX="${XER_PREFIX}"
        -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/FetchDXC.cmake"
    COMMENT "Fetching prebuilt DirectXShaderCompiler binaries"
)

# jxrlib — JPEG-XR codec: hand-written cmake overlay (upstream is makefile-only)
ep_cmake(jxrlib
    GIT https://github.com/4creators/jxrlib.git
    TAG 1ef17dd8b7b6e958241914c8911d942a43837233
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" -E copy
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/jxrlib/CMakeLists.txt"
            "<SOURCE_DIR>/"
)

# gperf — perfect-hash generator tool for fontconfig/skia-adjacent codegen
# gperf: savannah git misses the gnulib submodule — the release tarball is
# self-contained. Fetch, overlay the hand-written cmake, build+install.
add_custom_target(gperf ALL
    COMMAND "${CMAKE_COMMAND}"
        -DURL=https://ftp.gnu.org/pub/gnu/gperf/gperf-3.1.tar.gz
        -DOVERLAY="${CMAKE_SOURCE_DIR}/../../cmake/deps/gperf/CMakeLists.txt"
        -DPREFIX="${XER_PREFIX}"
        -DWORK="${CMAKE_BINARY_DIR}/gperfwork"
        -DTOOLCHAIN_FILE="${XER_TOOLCHAIN_FILE}"
        -DNINJA_EXE="${_ninja_exe}"
        -DLLVM_BIN="${XER_TOOLCHAINS}/llvm-project/bin"
        -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/FetchGperf.cmake"
    COMMENT "Building gperf from release tarball"
)

# --- wave 6: remaining imaging/document libraries -------------------------

# jbig2dec — jbig2 decoder (cmake upstream since 0.17)
ep_cmake(jbig2dec
    GIT https://github.com/ArtifexSoftware/jbig2dec.git
    TAG 0.20
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" -E copy
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/jbig2dec/CMakeLists.txt"
            "<SOURCE_DIR>/"
)

# libraw — raw camera image decoder (ships cmake upstream)
ep_cmake(libraw
    GIT https://github.com/LibRaw/LibRaw.git
    TAG 0.21.3
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" -E copy
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/libraw/CMakeLists.txt"
            "<SOURCE_DIR>/"
)
ExternalProject_Add_StepDependencies(libraw configure zlib libjpeg-turbo libwebp zstd xz)

# fontconfig — font discovery for skia (meson-only upstream)
ep_meson(fontconfig
    GIT https://gitlab.freedesktop.org/fontconfig/fontconfig.git
    TAG 2.15.0
    OPTIONS -Dtests=disabled -Ddoc=disabled -Dtools=disabled -Dc_args=-DXML_STATIC
)
ExternalProject_Add_StepDependencies(fontconfig configure freetype expat gperf)

ep_meson(pixman
    GIT https://gitlab.freedesktop.org/pixman/pixman.git
    TAG pixman-0.44.2
    OPTIONS -Dtests=disabled -Ddemos=disabled -Dgtk=disabled
)

ep_meson(cairo
    GIT https://gitlab.freedesktop.org/cairo/cairo.git
    TAG 1.18.2
    OPTIONS -Dtests=disabled -Dspectre=disabled -Dsymbol-lookup=disabled -Dgtk_doc=false -Dxlib=disabled -Dxcb=disabled
    PATCH "${CMAKE_COMMAND}" "-DSRC=<SOURCE_DIR>" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/CairoNoUtils.cmake"
)
ExternalProject_Add_StepDependencies(cairo configure zlib libpng freetype fontconfig pixman)



# --- wave 6b: extended ffmpeg codec/system library set ----------------------
# Portable libraries consumed by the extended ffmpeg feature set. Everything
# builds from source (or the documented prebuilt C distribution) through this
# superbuild into the shared prefix — no system package managers anywhere.
#
# Documented exclusions for this Windows x64 build:
#   mmal / omx-rpi / omx / rkmpp — ARM SoC vendor pipelines (Raspberry Pi /
#       Rockchip); no x64 Windows implementation exists at all.
#   decklink — requires the license-gated Blackmagic Desktop Video SDK,
#       which cannot be fetched automatically.
#   librsvg — needs the glib/gobject chain ported first (same blocker as
#       lensfun); the Rust side is now provisioned via cargo-c (rav1e).
#   libtorch — prebuilt binaries are MSVC /MD and clash with the static
#       /MT CRT of this toolchain; a source build is a separate effort.
#   libopenvino — prebuilt runtime staging is a follow-up (size/ABI).
#   libxavs / libxavs2 — custom unix-only build scripts (no cmake/meson,
#       no configure); not portable to the clang-cl shim.
#   libzvbi / libklvanc — autotools-only upstreams without
#       msvc support; they need bootstrap autoconf the posix shim lacks.
#       Tracked as follow-up overlay ports.
#   liblensfun — hard GLIB2 dependency upstream (even master); needs the
#       glib stack ported first, same follow-up as librsvg.
#   libvapoursynth — needs the VSScript import library staged from the
#       portable release archive; follow-up.
#   jni — Android-only ffmpeg feature; belongs to the Android native deps
#       build, not the Windows desktop toolchain.
#   libmfx — superseded upstream by oneVPL (already in this superbuild);
#       --enable-libvpl covers the same Quick Sync path.
#   libsmbclient — samba4 is a waf/python build with hard POSIX dependencies
#       (talloc/tevent/tdb plus nsswitch/pthreads semantics UCRT does not
#       provide); there is no maintained Windows port of the client library.
#   gnutls — needs the gmp/nettle/libtasn1 autotools chain ported first;
#       openssl already provides the TLS backend in this build, so this is
#       tracked as a follow-up rather than a blocker.

ep_meson(fribidi
    GIT https://github.com/fribidi/fribidi.git
    TAG v1.0.16
    OPTIONS -Dtests=false -Ddocs=false -Dbin=false
)

ep_meson(liblc3
    GIT https://github.com/google/liblc3.git
    TAG v1.1.3
)

# rubberband pins cpp_std=c++11 upstream, but the MSVC STL requires at
# least C++14 — override the standard through the meson builtin option.
ep_meson(rubberband
    GIT https://github.com/breakfastquay/rubberband.git
    TAG v3.3.0
    # jni/ladspa/vamp are end-user plugin hosts, useless to ffmpeg — and the
    # jni auto-probe picks up any stray host JDK, which cannot compile for
    # the Windows target.
    OPTIONS -Dcpp_std=c++17 -Djni=disabled -Dladspa=disabled -Dvamp=disabled
)

# The bundled msvc compat headers predate the UCRT: snprintf/vsnprintf are
# macros mapping to the long-gone _s variants (conflicting with ucrt
# stdio.h) and io.h is never pulled in, leaving close() undeclared.
ep_meson(libdvdread
    GIT https://code.videolan.org/videolan/libdvdread.git
    TAG 7.1.1
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/msvc/include/unistd.h" "-DMATCH=#define snprintf _snprintf" -DREPLACE= -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/msvc/include/unistd.h" "-DMATCH=#define vsnprintf _vsnprintf" -DREPLACE= -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/msvc/include/unistd.h" "-DMATCH=#include <direct.h>" "-DAFTER=#include <io.h>" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/msvc/include/os_types.h" "-DMATCH=#define snprintf _snprintf" -DREPLACE= -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
)

# Beyond the dvdread-style UCRT fixes: the bundled inttypes.h is an empty
# xine-era stub shadowing the real UCRT header (PRId64 undefined), sys/time.h
# lacks struct timeval/gettimeofday, and the printerrf macro falls into a
# non-variadic _MSC_VER branch that cannot compile format+args calls.
ep_meson(libdvdnav
    GIT https://code.videolan.org/videolan/libdvdnav.git
    TAG 7.0.0
    # WIN32_LEAN_AND_MEAN keeps winsock.h out of windows.h — its unguarded
    # struct timeval would otherwise collide with the sys/time.h shim.
    OPTIONS -Dc_args=-DWIN32_LEAN_AND_MEAN
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/msvc/include/unistd.h" "-DMATCH=#define snprintf _snprintf" -DREPLACE= -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/msvc/include/unistd.h" "-DMATCH=#define vsnprintf _vsnprintf" -DREPLACE= -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/msvc/include/unistd.h" "-DMATCH=#include <direct.h>" "-DAFTER=#include <io.h>" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/msvc/include/os_types.h" "-DMATCH=#define snprintf _snprintf" -DREPLACE= -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" -E rm -f "<SOURCE_DIR>/msvc/include/inttypes.h"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/msvc/include/sys/time.h" "-DMATCH=#include <time.h>" "-DAFTER_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/dvdnav/systime_tail.h" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/src/dvdnav_internal.h" "-DMATCH=#ifdef _MSC_VER" "-DREPLACE=#if 0" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/src/read_cache.c" "-DMATCH=#ifdef _MSC_VER" "-DREPLACE=#if 0" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
)
ExternalProject_Add_StepDependencies(libdvdnav configure libdvdread)

ep_cmake(qrencode
    GIT https://github.com/fukuchi/libqrencode.git
    TAG v4.1.1
    DEFINES WITH_TOOLS=OFF WITH_TESTS=OFF BUILD_SHARED_LIBS=OFF
            CMAKE_POLICY_VERSION_MINIMUM=3.5
)

ep_cmake(shaderc
    GIT https://github.com/google/shaderc.git
    TAG v2026.5
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" "-DSRC=<SOURCE_DIR>" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpShadercDeps.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/cmake/shaderc.pc.in" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/shaderc/pc_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/shaderc/pc_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
    DEFINES SHADERC_SKIP_TESTS=ON SHADERC_ENABLE_TESTS=OFF BUILD_SHARED_LIBS=OFF
            SPIRV_SKIP_TESTS=ON SPIRV_WERROR=OFF ENABLE_GLSLANG_BINARIES=OFF
            ENABLE_HLSL=OFF
)

# shaderc_util is built but upstream install rules skip it — XER links it.
ExternalProject_Add_Step(shaderc install-util
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "<BINARY_DIR>/libshaderc_util/shaderc_util.lib" "${XER_PREFIX}/lib/shaderc_util.lib"
    DEPENDEES install
    ALWAYS OFF
    WORKING_DIRECTORY "<BINARY_DIR>")
ep_cmake(theora
    # autotools-only upstream; the overlay port mirrors the Makefile.am
    # decoder/encoder static archive split, C fallbacks instead of x86 asm.
    GIT https://github.com/xiph/theora.git
    TAG v1.2.0
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" -E copy
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/theora/CMakeLists.txt"
            "<SOURCE_DIR>/"
)
ep_cmake(quirc
    GIT https://github.com/dlbeer/quirc.git
    TAG v1.2
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" -E copy
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/quirc/CMakeLists.txt"
            "<SOURCE_DIR>/"
)
# quirc ships no .pc upstream — ffmpeg probes it through pkg-config
file(WRITE "${XER_PREFIX}/lib/pkgconfig/quirc.pc"
"prefix=${XER_PREFIX}
libdir=\${prefix}/lib
includedir=\${prefix}/include
Name: quirc
Description: QR code decoder library
Version: 1.2
Libs: -L\${libdir} -lquirc
Cflags: -I\${includedir}
")

ep_cmake(gsm
    URL https://www.quut.com/gsm/gsm-1.0.19.tar.gz
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" -E copy
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/gsm/CMakeLists.txt"
            "<SOURCE_DIR>/"
)

ep_cmake(libmysofa
    GIT https://github.com/hoene/libmysofa.git
    TAG v1.3.5
    DEFINES BUILD_TESTS=OFF BUILD_SHARED_LIBS=OFF
            CMAKE_POLICY_VERSION_MINIMUM=3.5
)
ExternalProject_Add_StepDependencies(libmysofa configure zlib)

ep_cmake(xeve
    GIT https://github.com/mpeg5/xeve.git
    TAG v0.7.1
    DEFINES BUILD_SHARED_LIBS=OFF CMAKE_POLICY_VERSION_MINIMUM=3.5
    # upstream MSVC branch never assigns the ISA compile flags (MSVC cl does
    # not gate intrinsics) — clang-cl does, and it also rejects the trailing
    # space in `#include <intrin.h >` that cl tolerates.
    # clang-cl has no __xgetbv anywhere in its headers (clang spells it
    # _xgetbv) — use upstream's own inline-asm fallback instead of intrin.h.
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/src_base/xeve_util.c" "-DMATCH=#include <intrin.h >" "-DREPLACE=#include <intrin.h>" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/src_base/xeve_util.c" "-DMATCH=#if (defined(_WIN64) || defined(_WIN32)) && !defined(__GNUC__)" "-DREPLACE=#if 0" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/src_base/xeve_util.c" "-DMATCH=#elif defined(__GNUC__)" "-DREPLACE=#else" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/src_main/CMakeLists.txt" "-DMATCH=include(GenerateExportHeader)" "-DAFTER_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/xeve/msvc_isa_flags.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/CMakeLists.txt" "-DMATCH=add_subdirectory(app)" -DREPLACE= -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"

         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/src_main/CMakeLists.txt" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/xeve/dyninstall_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/xeve/dyninstall_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/CMakeLists.txt" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/xeve/mdflags_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/xeve/mdflags_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
)
ep_cmake(kvazaar
    GIT https://github.com/ultravideo/kvazaar.git
    TAG v2.3.2
    DEFINES BUILD_SHARED_LIBS=OFF
    # same MSVC-branch intrinsics assumption as xeve — clang-cl needs the
    # sse4.1 target feature flag on the sse41 strategy units.
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/CMakeLists.txt" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/kvazaar/msvc_anchor_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/kvazaar/msvc_anchor_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         # upstream names the static archive libkvazaar even for MSVC — the
         # pkg-config probe links -lkvazaar == kvazaar.lib.
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/CMakeLists.txt" "-DMATCH=set_target_properties(kvazaar PROPERTIES OUTPUT_NAME libkvazaar)" "-DREPLACE=" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         # static-only consumers must not see __declspec(dllimport)
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/src/kvazaarCMake.pc.in" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/kvazaar/pc_cflags_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/kvazaar/pc_cflags_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
)

ep_cmake(lcevcdec
    GIT https://github.com/v-novaltd/LCEVCdec.git
    TAG 4.3.2
    DEFINES VN_SDK_TESTS=OFF VN_SDK_SAMPLE_SOURCE=OFF
            CMAKE_POLICY_VERSION_MINIMUM=3.5
            # VN_SDK_FEATURE(SSE) is a compile-time feature; upstream assumes
            # MSVC's unguarded intrinsics. clang enforces target features, so
            # build the whole library at the sse4.1 baseline (universal since
            # Penryn 2008). AVX2 stays dispatch-gated on __AVX2__ upstream.
            "CMAKE_C_FLAGS=-msse4.1 -DVNDisablePublicAPI -DVNDisablePipelineAPI /winsysroot ${XER_TOOLCHAINS}/xwin /MT"
            "CMAKE_CXX_FLAGS=-msse4.1 -DVNDisablePublicAPI -DVNDisablePipelineAPI /winsysroot ${XER_TOOLCHAINS}/xwin /MT"
    # upstream clang-cl path includes MSVC.cmake bare, but the Compiler dir
    # is not on CMAKE_MODULE_PATH — anchor it to the including file.
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/cmake/modules/Compiler/ClangMSVC.cmake" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/lcevcdec/msvc_include_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/lcevcdec/msvc_include.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         # clang-cl implements neither _div128 nor the mingw fallback gate —
         # enable upstream's portable __int128 fallbacks for clang, and pull
         # intrin.h for __cpuid (MSVC gets it transitively, clang does not).
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/src/common/include/LCEVC/common/detail/clock_win32.h" "-DMATCH=#ifdef __MINGW32__" "-DREPLACE=#if defined(__MINGW32__) || defined(__clang__)" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/src/common/src/acceleration.c" "-DMATCH=#include <cpuid.h>" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/lcevcdec/cpuid_include.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"

         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/cmake/templates/lcevc_dec.pc.in" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/lcevcdec/pc_cflags_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/lcevcdec/pc_cflags_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
)
ep_cmake(pocketsphinx
    GIT https://github.com/cmusphinx/pocketsphinx.git
    TAG v5.1.1
    DEFINES BUILD_SHARED_LIBS=OFF CMAKE_POLICY_VERSION_MINIMUM=3.5
    # ffmpeg probes pocketsphinx/pocketsphinx.h — upstream v5 installs the
    # main header flat; mirror it into the conventional subdir layout.
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/CMakeLists.txt" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/pocketsphinx/pcinstall_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/pocketsphinx/pcinstall_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/include/pocketsphinx.h" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/pocketsphinx/hdrend_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/pocketsphinx/hdrend_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
)

ep_cmake(rabbitmq-c
    GIT https://github.com/alanxz/rabbitmq-c.git
    TAG v0.18.1
    DEFINES BUILD_SHARED_LIBS=OFF ENABLE_SSL_SUPPORT=OFF
            BUILD_EXAMPLES=OFF BUILD_TOOLS=OFF BUILD_TESTS=OFF
            CMAKE_POLICY_VERSION_MINIMUM=3.5
)

ep_cmake(gme
    GIT https://github.com/libgme/game-music-emu.git
    TAG 0.6.6
    DEFINES BUILD_SHARED_LIBS=OFF ENABLE_UBSAN=OFF
            CMAKE_POLICY_VERSION_MINIMUM=3.5
)

# Upstream cmake is linux-only (bash version.sh, gcc flags); the overlay in
# cmake/deps/uavs3d compiles the same decoder/decore/SIMD units directly.
ep_cmake(uavs3d
    # ffmpeg n7.1 consumes the 1.2-era API (com_seqh colour fields)
    GIT https://github.com/uavs3/uavs3d.git
    TAG 1.2
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" -E copy
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/uavs3d/CMakeLists.txt"
            "<SOURCE_DIR>/"
)
# uavs3d ships no .pc upstream — ffmpeg probes it through pkg-config and
# requires >= 1.1.41
file(WRITE "${XER_PREFIX}/lib/pkgconfig/uavs3d.pc"
"prefix=${XER_PREFIX}
libdir=\${prefix}/lib
includedir=\${prefix}/include
Name: uavs3d
Description: AVS3 decoder library
Version: 1.1.45
Libs: -L\${libdir} -luavs3d
Cflags: -I\${includedir}
")

# ffmpeg's opengl encoder needs the Khronos extension headers, which the
# Windows SDK does not ship (it only provides gl.h 1.1). Fetch them from the
# Khronos registries at configure time — single headers, no build step.
foreach(_glh IN ITEMS
        "https://raw.githubusercontent.com/KhronosGroup/OpenGL-Registry/main/api/GL/glext.h|GL/glext.h"
        "https://raw.githubusercontent.com/KhronosGroup/OpenGL-Registry/main/api/GL/wglext.h|GL/wglext.h"
        "https://raw.githubusercontent.com/KhronosGroup/EGL-Registry/main/api/KHR/khrplatform.h|KHR/khrplatform.h"
        "https://raw.githubusercontent.com/dyne/frei0r/master/include/frei0r.h|frei0r.h"
        "https://raw.githubusercontent.com/LMMS/lmms/master/include/ladspa.h|ladspa.h")
    string(REPLACE "|" ";" _parts "${_glh}")
    list(GET _parts 0 _url)
    list(GET _parts 1 _rel)
    if(NOT EXISTS "${XER_PREFIX}/include/${_rel}")
        file(DOWNLOAD "${_url}" "${XER_PREFIX}/include/${_rel}" STATUS _dlst)
        list(GET _dlst 0 _dlrc)
        if(NOT _dlrc EQUAL 0)
            file(REMOVE "${XER_PREFIX}/include/${_rel}")
            message(FATAL_ERROR "OpenGL header fetch failed: ${_url} ${_dlst}")
        endif()
    endif()
endforeach()

# win32 pthread subset shim — unix-oriented deps (libvmaf...) include
# <pthread.h>; the shim maps mutex/cond/thread creation onto windows
# primitives. deployed with the toolchain headers, never compiled as a lib.
file(COPY "${CMAKE_SOURCE_DIR}/../../cmake/deps/win32pthreads/pthread.h"
          "${CMAKE_SOURCE_DIR}/../../cmake/deps/win32pthreads/unistd.h"
     DESTINATION "${XER_PREFIX}/include")

ep_cmake(opencl-headers
    GIT https://github.com/KhronosGroup/OpenCL-Headers.git
    TAG v2024.10.24
    DEFINES BUILD_TESTING=OFF OPENCLHEADERS_INSTALL=ON
)

ep_cmake(opencl-icd-loader
    GIT https://github.com/KhronosGroup/OpenCL-ICD-Loader.git
    TAG v2024.10.24
    DEFINES BUILD_TESTING=OFF
            "OPENCL_ICD_LOADER_HEADERS_DIR=${XER_PREFIX}/include"
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/OpenCL.pc.in" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/opencl/pc_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/opencl/pc_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
)
ExternalProject_Add_StepDependencies(opencl-icd-loader configure opencl-headers)

ep_cmake(xxhash
    GIT https://github.com/Cyan4973/xxHash.git
    TAG v0.8.3
    SOURCE_SUBDIR cmake_unofficial
    DEFINES BUILD_SHARED_LIBS=OFF XXHASH_BUILD_XXHSUM=OFF
            CMAKE_POLICY_VERSION_MINIMUM=3.5
)

# ffmpeg hard-requires libplacebo's vulkan path (pl_vulkan_create), so the
# vulkan loader must be detectable: synthesize vulkan.pc (the loader install
# emits none on Windows) and point meson at the vk.xml registry explicitly.
file(WRITE "${XER_PREFIX}/lib/pkgconfig/vulkan.pc"
"prefix=${XER_PREFIX}
libdir=\${prefix}/lib
includedir=\${prefix}/include
Name: vulkan
Description: Vulkan loader
Version: 1.4.303
Libs: -L\${libdir} -lvulkan-1
Cflags: -I\${includedir}
")
# libplacebo's d3d11 path compiles HLSL-generated SPIR-V through the
# spirv-cross C API — build the upstream shared wrapper with the CLI and
# tests off.
ep_cmake(spirv-cross
    GIT https://github.com/KhronosGroup/SPIRV-Cross.git
    TAG vulkan-sdk-1.4.304.0
    DEFINES SPIRV_CROSS_CLI=OFF SPIRV_CROSS_ENABLE_TESTS=OFF
            SPIRV_CROSS_SHARED=ON SPIRV_CROSS_STATIC=ON
            SPIRV_CROSS_ENABLE_C_API=ON
)
ep_meson(libplacebo
    GIT https://code.videolan.org/videolan/libplacebo.git
    TAG v6.338.2
    OPTIONS -Dtests=false -Ddemos=false -Dopengl=disabled -Dlcms=disabled
            -Dd3d11=enabled -Dvulkan=enabled
            "-Dvulkan-registry=${XER_PREFIX}/share/vulkan/registry/vk.xml"
    # Python 3.12+ rejects passing an ElementTree into the ElementTree
    # constructor — v6.338.2 predates the strictness; parse the root element.
    # llvm-rc cannot read the UTF-8 copyright sign in the version resource
    # (no code_page 65001 support) — ASCII-fy it.
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/src/vulkan/utils_gen.py" "-DMATCH=VkXML(ET.parse(xmlfile))" "-DREPLACE=VkXML(ET.parse(xmlfile).getroot())" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/win32/libplacebo.rc.in" "-DMATCH=Copyright © 2017-2023" "-DREPLACE=Copyright (c) 2017-2023" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/win32/demos.rc.in" "-DMATCH=Copyright © 2017-2023" "-DREPLACE=Copyright (c) 2017-2023" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
)
ExternalProject_Add_StepDependencies(libplacebo configure xxhash vulkan-headers vulkan-loader spirv-cross)

string(TIMESTAMP XER_YEAR "%Y")
string(TIMESTAMP XER_DAY "%j")

# llvm-windres' internal preprocessor ignores INCLUDE — feed the xwin and
# prefix include dirs as -I args in the %.o: %.rc rule. The strings contain
# '$(...)' which cannot ride the ninja command line, so they go via files.
file(TO_CMAKE_PATH "${XER_PREFIX}" _ff_prefix)
file(TO_CMAKE_PATH "${XER_TOOLCHAINS}/xwin" _ff_xwin)
file(WRITE "${CMAKE_BINARY_DIR}/ep/ffmpeg-rcpatch-match.txt" "$(WINDRES) $(IFLAGS)")
file(WRITE "${CMAKE_BINARY_DIR}/ep/ffmpeg-rcpatch-replace.txt" "$(WINDRES) $(IFLAGS) -I'${_ff_prefix}/include' -I'${_ff_xwin}/VC/Tools/MSVC/${XER_MSVC_VER}/include' -I'${_ff_xwin}/Windows Kits/10/include/${XER_WINSDK_VER}/ucrt' -I'${_ff_xwin}/Windows Kits/10/include/${XER_WINSDK_VER}/um' -I'${_ff_xwin}/Windows Kits/10/include/${XER_WINSDK_VER}/shared' -I'${_ff_xwin}/Windows Kits/10/include/${XER_WINSDK_VER}/winrt'")

# ---------------------------------------------------------------------------
# ffmpeg extension libraries — wave 1: cmake/meson-native upstreams.
# every library builds static /MT into the shared prefix; ffmpeg probes them
# through pkg-config or flat -l checks.
# ---------------------------------------------------------------------------

ep_meson(dav1d
    GIT https://github.com/videolan/dav1d.git
    TAG 1.5.1
    OPTIONS -Denable_tests=false -Denable_tools=false -Denable_examples=false
)

ep_meson(libvmaf
    GIT https://github.com/Netflix/vmaf.git
    TAG v3.0.0
    SOURCE_SUBDIR libvmaf
    OPTIONS -Dbuilt_in_models=true -Denable_tests=false -Denable_docs=false
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/libvmaf/meson.build" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/libvmaf/tools_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/libvmaf/tools_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         # the MSVC fallback redefines __builtin_clz — clang-cl has the real
         # builtins, so the fallback must not engage for it.
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/libvmaf/src/feature/integer_vif.h" "-DMATCH=#ifdef _MSC_VER" "-DREPLACE=#if defined(_MSC_VER) && !defined(__clang__)" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         # unistd.h does not exist on windows; the file already branches on
         # _WIN32 for the actual mkdir primitive.
         COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_SOURCE_DIR}/../../cmake/deps/libvmaf/mkdirp.c" "<SOURCE_DIR>/libvmaf/src/feature/mkdirp.c"
         COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_SOURCE_DIR}/../../cmake/deps/libvmaf/mkdirp.h" "<SOURCE_DIR>/libvmaf/src/feature/mkdirp.h"
         # MSVC 14.44 STL needs c++17 minimum — upstream defaults to c++11.
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/libvmaf/meson.build" "-DMATCH=cpp_std=c++11" "-DREPLACE=cpp_std=c++17" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/libvmaf/src/log.c" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/libvmaf/unistdh_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/libvmaf/unistdh_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         # stderr-ansi detection only colors terminal output — irrelevant for
         # a library build consumed by ffmpeg; stub it off on windows.
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/libvmaf/src/log.c" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/libvmaf/isatty_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/libvmaf/isatty_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
)

ep_meson(librist
    GIT https://code.videolan.org/rist/librist.git
    TAG v0.2.11
    OPTIONS -Dtest=false -Dbuilt_tools=false
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/meson.build" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/librist/deps_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/librist/deps_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/meson.build" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/librist/pc_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/librist/pc_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
)

ep_meson(openh264
    GIT https://github.com/cisco/openh264.git
    TAG v2.6.0
    OPTIONS -Dtests=disabled
)

# ffmpeg n7.1's libsvtav1 wrapper predates the svt-av1 3.0 API break
# (svt_av1_enc_init_handle lost the app-data argument) — pin the last 2.x.
ep_cmake(svtav1
    GIT https://gitlab.com/AOMediaCodec/SVT-AV1.git
    TAG v2.2.0
    DEFINES BUILD_SHARED_LIBS=OFF BUILD_TESTING=OFF BUILD_APPS=OFF
            ENABLE_NASM=OFF CMAKE_POLICY_VERSION_MINIMUM=3.5
)

ep_cmake(vvenc
    GIT https://github.com/fraunhoferhhi/vvenc.git
    TAG v1.13.1
    DEFINES BUILD_SHARED_LIBS=OFF VVENC_ENABLE_WERROR=OFF
            VVENC_ENABLE_INSTALL_PKGCONFIG=ON VVENC_ENABLE_INSTALL_LIB=ON
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/source/Lib/vvenc/CMakeLists.txt" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/vvenc/msvc_simd_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/vvenc/msvc_simd_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
)

# xevd — sister project of xeve: same microsoft-intrinsics assumptions and
# hardcoded /MD genex — the xeve patch fragments apply verbatim in shape but
# the anchor text lives in xevd's own cmake, patched below when validated.
ep_cmake(xevd
    GIT https://github.com/mpeg5/xevd.git
    TAG v0.5.0
    DEFINES BUILD_SHARED_LIBS=OFF CMAKE_POLICY_VERSION_MINIMUM=3.5
    # same upstream family as xeve — identical MSVC-branch defects: trailing
    # space in the intrin.h include, missing __xgetbv in clang-cl, hardcoded
    # /MD genex, dll-import decorations on a static archive.
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/src_base/xevd_util.c" "-DMATCH=#include <intrin.h >" "-DREPLACE=#include <intrin.h>" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/src_base/xevd_util.c" "-DMATCH=#if (defined(_WIN64) || defined(_WIN32)) && !defined(__GNUC__)" "-DREPLACE=#if 0" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/src_base/xevd_util.c" "-DMATCH=#elif defined( __GNUC__)" "-DREPLACE=#else" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/src_base/CMakeLists.txt" "-DMATCH=include(GenerateExportHeader)" "-DAFTER_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/xevd/isa_flags.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/src_main/CMakeLists.txt" "-DMATCH=include(GenerateExportHeader)" "-DAFTER_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/xevd/isa_flags.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/CMakeLists.txt" "-DMATCH=add_subdirectory(app)" -DREPLACE= -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/src_main/CMakeLists.txt" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/xevd/dyninstall_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/xevd/dyninstall_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/CMakeLists.txt" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/xevd/mdflags_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/xevd/mdflags_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
)

ep_cmake(aribcaption
    GIT https://github.com/xqq/libaribcaption.git
    TAG v1.1.1
    DEFINES BUILD_SHARED_LIBS=OFF ARIBCC_USE_CORETEXT=OFF ARIBCC_USE_DIRECTWRITE=ON
)

ep_cmake(snappy
    GIT https://github.com/google/snappy.git
    TAG 1.2.2
    DEFINES BUILD_SHARED_LIBS=OFF SNAPPY_BUILD_TESTS=OFF SNAPPY_BUILD_BENCHMARKS=OFF
)

ep_cmake(lcms2
    # autotools-only upstream — overlay port compiles the flat src/*.c set.
    GIT https://github.com/mm2/Little-CMS.git
    TAG lcms2.17
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" -E copy
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/lcms2/CMakeLists.txt"
            "<SOURCE_DIR>/"
)

ep_cmake(libssh
    GIT https://git.libssh.org/projects/libssh.git
    TAG libssh-0.11.2
    DEFINES BUILD_SHARED_LIBS=OFF WITH_EXAMPLES=OFF BUILD_TESTING=OFF
            WITH_ZLIB=ON WITH_GSSAPI=OFF WITH_NACL=OFF
)

# upstream only emits libssh.pc under UNIX-or-MINGW, which is neither true on
# the windows CI host nor reliable through the cross shim — write it
# deterministically after install instead.
file(TO_CMAKE_PATH "${XER_PREFIX}" XER_PREFIX_FW)
file(WRITE "${CMAKE_BINARY_DIR}/ep/libssh-pc.cmake"
"file(WRITE [[${XER_PREFIX_FW}/lib/pkgconfig/libssh.pc]] [[
prefix=${XER_PREFIX_FW}
exec_prefix=\${prefix}
libdir=\${exec_prefix}/lib
includedir=\${prefix}/include

Name: libssh
Description: The SSH Library
Version: 0.11.2
Libs: -L\${libdir} -lssh
Requires.private: openssl
Libs.private: -lws2_32 -lz -lshell32 -liphlpapi
Cflags: -I\${includedir} -DLIBSSH_STATIC
]])
")
ExternalProject_Add_Step(libssh pcfile
    COMMAND "${CMAKE_COMMAND}" -P "${CMAKE_BINARY_DIR}/ep/libssh-pc.cmake"
    DEPENDEES install)

ep_cmake(srt
    GIT https://github.com/Haivision/srt.git
    TAG v1.5.4
    DEFINES ENABLE_SHARED=OFF ENABLE_STATIC=ON ENABLE_APPS=OFF ENABLE_TESTING=OFF
            CMAKE_POLICY_VERSION_MINIMUM=3.5
            USE_ENCLIB=openssl "OPENSSL_ROOT_DIR=${XER_PREFIX}"
            ENABLE_STDCXX_SYNC=ON
)
# srt's cmake installs the archive as srt_static.lib but its pkg-config file
# advertises -lsrt — publish the alias so linkers resolve it.
ExternalProject_Add_Step(srt libalias
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${XER_PREFIX}/lib/srt_static.lib" "${XER_PREFIX}/lib/srt.lib"
    # upstream emits 'ws2_32.lib' in Libs.private — a bare filename that
    # compile probes mistake for a source input; use the -l spelling.
    COMMAND "${CMAKE_COMMAND}"
            "-DFILE=${XER_PREFIX}/lib/pkgconfig/srt.pc"
            "-DMATCH=Libs.private:  ws2_32.lib"
            "-DREPLACE=Libs.private: -lws2_32"
            -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
    DEPENDEES install)

# srt/libssh link openssl as their crypto backend — without the edge their
# configure probes race the openssl build (ninja schedules them in parallel).
ExternalProject_Add_StepDependencies(srt configure openssl)
ExternalProject_Add_StepDependencies(libssh configure openssl zlib)


ep_cmake(chromaprint
    GIT https://github.com/acoustid/chromaprint.git
    TAG v1.6.0
    DEFINES BUILD_SHARED_LIBS=OFF FFT_LIB=kissfft BUILD_TESTS=OFF BUILD_TOOLS=OFF
    # static consumers must not see __declspec(dllimport) — carry NODLL in the pc.
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/libchromaprint.pc.cmake" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/chromaprint/pc_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/chromaprint/pc_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
)

# ffmpeg --enable-libtwolame: upstream is autotools; overlay compiles libtwolame/ verbatim.
# ffmpeg --enable-libspeex: 1.2.1 predates meson support — pin the master
# commit that carries the meson port (also fixes an OOB write in bits reading).
# ffmpeg --enable-librtmp: upstream is a plain makefile; overlay compiles librtmp
# with NO_CRYPTO — RTMPE needs OpenSSL, which stays CI-only on windows.
ep_cmake(rtmpdump
    GIT https://repo.or.cz/rtmpdump.git
    TAG 138fdb258d9fc26f1843fd1b891180416c9dc575
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" -E copy
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/rtmpdump/CMakeLists.txt"
            "<SOURCE_DIR>/"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/librtmp/rtmp_sys.h" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/rtmpdump/msvc_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/rtmpdump/msvc_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
)
# ffmpeg --enable-libmodplug: Konstanty/libmodplug carries an upstream cmake port
# (no release tags — pin the master commit).
ep_cmake(modplug
    GIT https://github.com/Konstanty/libmodplug.git
    TAG e1930a2f23607ae1af0ed2362bcc9e49293e2fc7
    DEFINES BUILD_SHARED_LIBS=OFF CMAKE_POLICY_VERSION_MINIMUM=3.5
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/CMakeLists.txt" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/modplug/pc_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/modplug/pc_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/CMakeLists.txt" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/modplug/stdc_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/modplug/stdc_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/libmodplug.pc.in" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/modplug/pccflags_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/modplug/pccflags_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
        COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/CMakeLists.txt" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/modplug/pcprefix_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/modplug/pcprefix_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
)
# ffmpeg --enable-libvpx: upstream configure/make only speaks gcc flags, so the
# build uses clang in gnu driver mode targeting the MSVC ABI (objects are
# lld-link compatible). vpx refuses in-tree builds — configure runs in the
# binary dir against the pristine sources.
file(TO_CMAKE_PATH "${XER_TOOLCHAINS}/xwin" XER_XWIN_FW)
# clang's own resource headers (emmintrin & friends) must precede the xwin
# MSVC headers in gnu-driver mode: MSVC's intrinsic headers use extern decls
# the gnu driver does not implement, which leaves undefined _mm_* symbols.
file(GLOB _clang_res "${XER_TOOLCHAINS}/llvm-project/lib/clang/*/include")
list(GET _clang_res 0 XER_CLANG_RES)
set(XER_PREFIX_FW "${XER_PREFIX}")
file(TO_CMAKE_PATH "${XER_PREFIX}" XER_PREFIX_FW)
set(XER_XWIN "${XER_XWIN_FW}")
configure_file("${CMAKE_SOURCE_DIR}/../../cmake/deps/vpx/cc.sh.in"
    "${CMAKE_BINARY_DIR}/ep/vpx-cc.sh" @ONLY)
configure_file("${CMAKE_SOURCE_DIR}/../../cmake/deps/vpx/cxx.sh.in"
    "${CMAKE_BINARY_DIR}/ep/vpx-cxx.sh" @ONLY)
file(TO_CMAKE_PATH "${XER_TOOLCHAINS}/posix" _vpx_posix)
file(TO_CMAKE_PATH "${XER_TOOLCHAINS}/llvm-project/bin" _vpx_llvmbin)
file(TO_CMAKE_PATH "${XER_TOOLCHAINS}/nasm" _vpx_nasm)
file(TO_CMAKE_PATH "${XER_TOOLCHAINS}/perl/perl/bin" _vpx_perl)
if(CMAKE_HOST_WIN32)
    set(_vpx_pathsep ";")
else()
    set(_vpx_pathsep ":")
endif()
# the busybox posix layer has no /tmp — vpx configure honors TMPDIR
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/ep/vpx-tmp")
file(TO_CMAKE_PATH "${CMAKE_BINARY_DIR}/ep/vpx-tmp" _vpx_tmp)
file(WRITE "${CMAKE_BINARY_DIR}/ep/vpx-env.sh"
    "export PATH='${_vpx_posix}${_vpx_pathsep}${_vpx_llvmbin}${_vpx_pathsep}${_vpx_nasm}${_vpx_pathsep}${_vpx_perl}${_vpx_pathsep}$ENV{PATH}'
"
    "export TMPDIR='${_vpx_tmp}'
"
    "export CC='sh ${CMAKE_BINARY_DIR}/ep/vpx-cc.sh'
"
    "export CXX='sh ${CMAKE_BINARY_DIR}/ep/vpx-cxx.sh'
"
    "export LD='sh ${CMAKE_BINARY_DIR}/ep/vpx-cc.sh'
"
    "export AR=llvm-ar
"
    "export STRIP=llvm-strip
"
)
set(XER_XWIN "${XER_XWIN_FW}")
set(Vpx_SOURCE_DIR "${CMAKE_BINARY_DIR}/ep/vpx/src/vpx")
configure_file("${CMAKE_SOURCE_DIR}/../../cmake/deps/vpx/configure.sh.in"
    "${CMAKE_BINARY_DIR}/ep/vpx-configure.sh" @ONLY)
ExternalProject_Add(vpx
    GIT_REPOSITORY https://github.com/webmproject/libvpx.git
    GIT_TAG v1.13.1
    GIT_SHALLOW TRUE
    PREFIX "${CMAKE_BINARY_DIR}/ep/vpx"
    INSTALL_DIR "${XER_PREFIX}"
    # busybox diff has no --version; probe diff on /dev/null instead
    PATCH_COMMAND "${CMAKE_COMMAND}"
        "-DFILE=<SOURCE_DIR>/configure"
        "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/vpx/diff_match.txt"
        "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/vpx/diff_replace.txt"
        -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
    CONFIGURE_COMMAND "${XER_SH}" -c "cd <BINARY_DIR> && sh '${CMAKE_BINARY_DIR}/ep/vpx-configure.sh' <BINARY_DIR>"
    BUILD_COMMAND "${XER_SH}" -c ". '${CMAKE_BINARY_DIR}/ep/vpx-env.sh' && cd <BINARY_DIR> && exec '${XER_MAKE}' -j4"
    INSTALL_COMMAND "${XER_SH}" -c ". '${CMAKE_BINARY_DIR}/ep/vpx-env.sh' && cd <BINARY_DIR> && exec '${XER_MAKE}' install"
    LOG_CONFIGURE TRUE LOG_BUILD TRUE LOG_INSTALL TRUE
    USES_TERMINAL_DOWNLOAD TRUE USES_TERMINAL_UPDATE TRUE
)

# ffmpeg --enable-libopenmpt: GNU-makefile build (no configure); the mingw
# cross prefix in config-mingw-w64.mk is overridden by plain CC/CXX/AR make
# variables pointing at the gnu-driver clang wrappers shared with libvpx.
foreach(w cc cxx)
    configure_file("${CMAKE_SOURCE_DIR}/../../cmake/deps/vpx/${w}.sh.in"
        "${CMAKE_BINARY_DIR}/ep/openmpt-${w}.sh" @ONLY)
endforeach()
configure_file("${CMAKE_SOURCE_DIR}/../../cmake/deps/openmpt/ccfilt.sh.in"
    "${CMAKE_BINARY_DIR}/ep/openmpt-ccfilt.sh" @ONLY)
configure_file("${CMAKE_SOURCE_DIR}/../../cmake/deps/openmpt/cxxfilt.sh.in"
    "${CMAKE_BINARY_DIR}/ep/openmpt-cxxfilt.sh" @ONLY)
configure_file("${CMAKE_SOURCE_DIR}/../../cmake/deps/openmpt/build.sh.in"
    "${CMAKE_BINARY_DIR}/ep/openmpt-build.sh" @ONLY)
configure_file("${CMAKE_SOURCE_DIR}/../../cmake/deps/openmpt/install.sh.in"
    "${CMAKE_BINARY_DIR}/ep/openmpt-install.sh" @ONLY)
file(WRITE "${CMAKE_BINARY_DIR}/ep/openmpt-env.sh"
    "export PATH='${_vpx_posix}${_vpx_pathsep}${_vpx_llvmbin}${_vpx_pathsep}$ENV{PATH}'
"
)
ExternalProject_Add(openmpt
    GIT_REPOSITORY https://github.com/OpenMPT/openmpt.git
    GIT_TAG libopenmpt-0.7.9
    GIT_SHALLOW TRUE
    PREFIX "${CMAKE_BINARY_DIR}/ep/openmpt"
    INSTALL_DIR "${XER_PREFIX}"
    CONFIGURE_COMMAND "${CMAKE_COMMAND}" -E echo "openmpt needs no configure"
    BUILD_COMMAND "${XER_SH}" "${CMAKE_BINARY_DIR}/ep/openmpt-build.sh" <SOURCE_DIR>
    INSTALL_COMMAND "${XER_SH}" "${CMAKE_BINARY_DIR}/ep/openmpt-install.sh" <SOURCE_DIR>
    BUILD_IN_SOURCE TRUE
    LOG_BUILD TRUE LOG_INSTALL TRUE
    USES_TERMINAL_DOWNLOAD TRUE USES_TERMINAL_UPDATE TRUE
)

# ffmpeg --enable-lv2: the drobilla/lv2 meson chain — zix, serd, sord, sratom,
# lilv plus the lv2 spec bundle. No release tags are continuous here, so each
# ep pins the verified master commit.
ep_meson(zix
    GIT https://github.com/drobilla/zix.git
    TAG 3a026cd65b26eba0c8c60c7f8fdaa9acd97ba4b6
    OPTIONS -Dtests=disabled -Dbenchmarks=disabled -Ddocs=disabled
)
ep_meson(lv2spec
    GIT https://github.com/lv2/lv2.git
    TAG 3c57dae600a5ad8d05acd53ee3490f7d91cb7be6
    OPTIONS -Ddocs=disabled -Dbundles=false -Dlint=false
)
ep_meson(serd
    GIT https://github.com/drobilla/serd.git
    TAG 3c7e7b1c1376083c4236e95f13e4f495dfb2e5cc
    OPTIONS -Dtests=disabled -Dtools=disabled -Ddocs=disabled
)
ep_meson(sord
    GIT https://github.com/drobilla/sord.git
    TAG 4b5232bb91e7f2f1b84df384494d073fabbcd312
    OPTIONS -Dtests=disabled -Dtools=disabled -Ddocs=disabled
)
ep_meson(sratom
    GIT https://github.com/lv2/sratom.git
    TAG 9e8ee84eed502e6030ce8bb49694fd28542b08fc
    OPTIONS -Dtests=disabled -Ddocs=disabled
)
ep_meson(lilv
    GIT https://github.com/lv2/lilv.git
    TAG 4b8f30055fa5cb4134a2eb45fc1555bc04289314
    OPTIONS -Dtests=disabled -Dtools=disabled -Ddocs=disabled -Dbindings_cpp=disabled -Dbindings_py=disabled
)
ExternalProject_Add_StepDependencies(sord configure zix serd)
ExternalProject_Add_StepDependencies(sratom configure serd lv2spec sord)
ExternalProject_Add_StepDependencies(lilv configure zix serd sord sratom lv2spec)

# ffmpeg --enable-libopencore-amrnb/wb: autotools over the PacketVideo OpenCORE
# tree; overlay compiles amr_nb dec+enc and amr_wb dec with upstream exclusions.
ep_cmake(opencore-amr
    GIT https://git.code.sf.net/p/opencore-amr/code
    TAG 7dba8c32238418ce0b316a852b2224df586ca896
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" -E copy
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/opencore-amr/CMakeLists.txt"
            "<SOURCE_DIR>/"
)
# ffmpeg --enable-libdavs2: upstream ships vs2013 projects; overlay builds the
# decoder with the upstream windows configw.h (win32 threads).
ep_cmake(davs2
    GIT https://github.com/pkuvcl/davs2.git
    TAG b41cf117452e2d73d827f02d3e30aa20f1c721ac
    DEFINES CMAKE_ASM_NASM_OBJECT_FORMAT=win64
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" -E copy
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/davs2/CMakeLists.txt"
            "<SOURCE_DIR>/"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/source/davs2.h" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/davs2/api_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/davs2/api_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/source/common/vec/intrinsic.h" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/davs2/intrin_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/davs2/intrin_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
)
# ffmpeg --enable-libxvid: upstream autotools+nasm asm; overlay compiles the
# portable C fallbacks with ARCH_IS_GENERIC (asm dirs excluded).
ep_cmake(xvidcore
    GIT https://github.com/Distrotech/xvidcore.git
    TAG d5edc00031c3c662102b74c5c587d9c46d514573
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" -E copy
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/xvidcore/CMakeLists.txt"
            "<SOURCE_DIR>/"
)
# ffmpeg --enable-libflite: upstream autotools; overlay mirrors the library split
# ffmpeg links (core + cmulex/usenglish + cmu voices).
ep_cmake(flite
    GIT https://github.com/festvox/flite.git
    TAG v2.2
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" -E copy
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/flite/CMakeLists.txt"
            "<SOURCE_DIR>/"
        COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/src/utils/cst_url.c"
            "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/flite/winsock_match.txt"
            "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/flite/winsock_replace.txt"
            -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
)
# ffmpeg --enable-libcelt: upstream autotools; overlay compiles the float build
# (fixed-point static modes are mutually exclusive upstream).
ep_cmake(celt
    GIT https://gitlab.xiph.org/xiph/celt.git
    TAG e18de7747fb1655e66bf8d291560587036bfe53c
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" -E copy
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/celt/CMakeLists.txt"
            "<SOURCE_DIR>/"
        COMMAND "${CMAKE_COMMAND}" -E copy
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/celt/PrefixSymbols.cmake"
            "<SOURCE_DIR>/"
        # celt.h maps EXPORT to __declspec(dllexport) on WIN32 unconditionally;
        # in a static archive that emits /EXPORT:<plain-name> linker directives
        # the celt011 objcopy renaming cannot rewrite — the linker then demands
        # the un-prefixed symbols. Gate the dllexport behind an opt-in macro.
        COMMAND "${CMAKE_COMMAND}"
            "-DFILE=<SOURCE_DIR>/libcelt/celt.h"
            "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/celt/dllexport_match.txt"
            "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/celt/dllexport_replace.txt"
            -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
)
# ffmpeg --enable-libaribb24: upstream autotools; overlay compiles the five
# core C sources (png-dependent drcs rendering is optional and off).
ep_cmake(aribb24
    GIT https://github.com/nkoriyama/aribb24.git
    TAG 5e9be272f96e00f15a2f3c5f8ba7e124862aec38
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" -E copy
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/aribb24/CMakeLists.txt"
            "<SOURCE_DIR>/"
)
# ffmpeg --enable-libzimg: upstream autotools; overlay mirrors the per-file isa
# flag layout (-mavx512f family, -mavx2, -mf16c) and compiles the x86 dispatch.
ep_cmake(zimg
    GIT https://github.com/sekrit-twc/zimg.git
    TAG release-3.0.5
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" -E copy
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/zimg/CMakeLists.txt"
            "<SOURCE_DIR>/"
)
# ffmpeg --enable-libsoxr --enable-libzimg --enable-libaribb24 --enable-libcelt --enable-libflite --enable-libxvid --enable-libdavs2 --enable-libopencore-amrnb --enable-libopencore-amrwb --enable-lv2 --enable-libvpx --enable-libopenmpt: upstream cmake-native resampler.
ep_cmake(soxr
    GIT https://github.com/chirlu/soxr.git
    TAG 0.1.3
    DEFINES BUILD_SHARED_LIBS=OFF WITH_OPENMP=OFF BUILD_TESTS=OFF BUILD_EXAMPLES=OFF
            WITH_LSR_BINDINGS=OFF CMAKE_POLICY_VERSION_MINIMUM=3.5
)
# ffmpeg --enable-libilbc: webrtc iLBC repackaged with upstream cmake.
ep_cmake(ilbc
    GIT https://github.com/TimothyGu/libilbc.git
    TAG v3.0.4
    DEFINES BUILD_SHARED_LIBS=OFF CMAKE_POLICY_VERSION_MINIMUM=3.5
)
# ffmpeg --enable-libvo-amrwbenc: VisualOn encoder, no upstream cmake; overlay
# compiles the amrwbenc/common sources with the public enc_if wrapper.
ep_cmake(vo-amrwbenc
    GIT https://github.com/mstorsjo/vo-amrwbenc.git
    TAG v0.1.3
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" -E copy
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/vo-amrwbenc/CMakeLists.txt"
            "<SOURCE_DIR>/"
        COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/amrwbenc/src/oper_32b.c"
            "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/vo-amrwbenc/inline_match.txt"
            "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/vo-amrwbenc/inline_replace.txt"
            -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
)
# ffmpeg --enable-libshine: upstream autotools; overlay compiles src/lib sans the
# x86/arm assembly kernel variants (the C kernel table covers x64 windows).
ep_cmake(shine
    GIT https://github.com/toots/shine.git
    TAG 3.1.1
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" -E copy
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/shine/CMakeLists.txt"
            "<SOURCE_DIR>/"
)
ep_meson(speex
    GIT https://github.com/xiph/speex.git
    TAG 09b569d1b437e5edccf3406a38714ad795e46d38
    OPTIONS -Dtest-binaries=disabled -Dtools=disabled
)
ep_cmake(twolame
    GIT https://github.com/njh/twolame.git
    TAG 0.4.0
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" -E copy
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/twolame/CMakeLists.txt"
            "<SOURCE_DIR>/"
)
ep_cmake(fdk-aac
    GIT https://github.com/mstorsjo/fdk-aac.git
    TAG v2.0.3
    DEFINES BUILD_SHARED_LIBS=OFF BUILD_PROGRAMS=OFF FDK_AAC_INSTALL_CMAKE_MODULE=OFF
)

ep_cmake(highway
    GIT https://github.com/google/highway.git
    TAG 1.2.0
    DEFINES BUILD_SHARED_LIBS=OFF HWY_ENABLE_TESTS=OFF HWY_ENABLE_EXAMPLES=OFF
            HWY_ENABLE_CONTRIB=ON HWY_ENABLE_INSTALL=ON HWY_SYSTEM_GTEST=OFF
)

ep_cmake(libjxl
    GIT https://github.com/libjxl/libjxl.git
    TAG v0.11.1
    DEFINES BUILD_SHARED_LIBS=OFF BUILD_TESTING=OFF CMAKE_POLICY_VERSION_MINIMUM=3.5
            JPEGXL_ENABLE_TOOLS=OFF JPEGXL_ENABLE_MANPAGES=OFF JPEGXL_ENABLE_BENCHMARK=OFF
            JPEGXL_ENABLE_EXAMPLES=OFF JPEGXL_ENABLE_JPEGLI=OFF JPEGXL_ENABLE_VIEWERS=OFF
            JPEGXL_ENABLE_PLUGINS=OFF JPEGXL_ENABLE_DEVTOOLS=OFF JPEGXL_ENABLE_JNI=OFF
            JPEGXL_ENABLE_OPENEXR=OFF JPEGXL_ENABLE_SKCMS=OFF JPEGXL_BUNDLE_SKCMS=OFF
            JPEGXL_ENABLE_LCMS=ON JPEGXL_FORCE_SYSTEM_BROTLI=ON JPEGXL_FORCE_SYSTEM_HWY=ON
            JPEGXL_FORCE_SYSTEM_LCMS2=ON JPEGXL_ENABLE_DOXYGEN=OFF
            "HWY_LIBRARY=${XER_PREFIX}/lib/hwy.lib" "HWY_INCLUDE_DIR=${XER_PREFIX}/include"
            "CMAKE_PREFIX_PATH=${XER_PREFIX}"
    # consumers of the static archive need JXL_STATIC_DEFINE; freedesktop
    # pkg-config does not honor Cflags.private, so carry it in plain Cflags.
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/lib/jxl/libjxl.pc.in" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/libjxl/pc_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/libjxl/pc_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
)

ep_cmake(leptonica
    GIT https://github.com/DanBloomberg/leptonica.git
    TAG 1.85.0
    DEFINES BUILD_SHARED_LIBS=OFF SW_BUILD=OFF
            "CMAKE_PREFIX_PATH=${XER_PREFIX}"
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/CMakeLists.txt" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/leptonica/lzma_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/leptonica/lzma_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         # upstream installs lept_Release.pc — pkg-config probes the bare lept.
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/CMakeLists.txt" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/leptonica/pc_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/leptonica/pc_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         # the generated LeptonicaConfig.cmake substitutes the dependency
         # conditions with empty if() — find_dependency never runs and the
         # exported target's transitive WebP/openjp2 references dangle.
         # XER always builds leptonica with the full image chain.
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/cmake/templates/LeptonicaConfig.cmake.in" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/leptonica/cfgwebp_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/leptonica/cfgwebp_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/cmake/templates/LeptonicaConfig.cmake.in" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/leptonica/cfgopenjpeg_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/leptonica/cfgopenjpeg_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
)

ep_cmake(tesseract
    GIT https://github.com/tesseract-ocr/tesseract.git
    TAG 5.5.0
    DEFINES BUILD_SHARED_LIBS=OFF BUILD_TESTS=OFF BUILD_TRAINING_TOOLS=OFF
            SW_BUILD=OFF DISABLE_CURL=ON USE_SYSTEM_ICU=ON
            CMAKE_POLICY_VERSION_MINIMUM=3.5
            # cross builds cannot execute try_run probes — preset the leptonica
            # tiff capability probe results (leptonica in-prefix has tiff).
            "LEPT_TIFF_RESULT=0" "LEPT_TIFF_COMPILE_SUCCESS=TRUE"
            "CMAKE_PREFIX_PATH=${XER_PREFIX}"
    # leptonica's exported target carries ZLIB::ZLIB / image-format targets in
    # its link interface without finding them — find them first.
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/CMakeLists.txt" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/tesseract/zlib_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/tesseract/zlib_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_SOURCE_DIR}/../../cmake/deps/tesseract/CheckFunctions.cmake" "<SOURCE_DIR>/cmake/CheckFunctions.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/CMakeLists.txt" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/tesseract/link_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/tesseract/link_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/CMakeLists.txt"
            "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/tesseract/archive_match.txt"
            "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/tesseract/archive_replace.txt"
            -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/tesseract.pc.cmake"
            "-DMATCH=Requires.private: lept" "-DREPLACE=Requires.private: lept libarchive"
            -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
)

# configure-time consumers must not race their providers — ninja otherwise
# schedules them in parallel and the find_package probe fails intermittently.
ExternalProject_Add_StepDependencies(libjxl configure brotli highway lcms2)
ExternalProject_Add_StepDependencies(leptonica configure zlib libpng libjpeg-turbo libtiff libwebp openjpeg)
ExternalProject_Add_StepDependencies(tesseract configure leptonica)


# ---------------------------------------------------------------- rav1e ---
# Pure-Rust AV1 encoder — the C-API packaging goes through cargo-c. The Rust
# toolchain is provisioned by Install.ps1 into third_party/toolchains/rust.
ep_cargo_c(rav1e
    GIT https://github.com/xiph/rav1e.git
    TAG v0.7.1
)

# ffmpeg --enable-libass: meson since 0.17 — the fribidi/fontconfig/freetype/
# harfbuzz chain is already in the prefix.
ep_meson(libass
    GIT https://github.com/libass/libass.git
    TAG 0.17.4
    OPTIONS -Dtest=disabled -Dcompare=disabled -Dprofile=disabled -Dfuzz=disabled
            -Dfontconfig=enabled
)

ExternalProject_Add_StepDependencies(libass configure freetype fribidi fontconfig harfbuzz)

# host tools (bin2c) must RUN on the build host: clang-cl/windows on the
# windows CI, the system cc on a unix host.
if(CMAKE_HOST_WIN32)
    set(_ff_hostcc "--host-cc=clang-cl")
    set(_ff_hostcflags "--host-cflags='/winsysroot ${_ff_xwin} -fuse-ld=lld'")
    set(_ff_hostldflags "--host-ldflags='/winsysroot ${_ff_xwin} -fuse-ld=lld'")
else()
    set(_ff_hostcc "--host-cc=cc")
    set(_ff_hostcflags "")
    set(_ff_hostldflags "")
endif()

ep_automake(ffmpeg
    # release tarball instead of a full clone — the FFmpeg.git history is
    # hundreds of MB and the CI "Receiving objects" step stalls for minutes.
    URL https://ffmpeg.org/releases/ffmpeg-7.1.1.tar.xz
    URL_HASH 733984395e0dbbe5c046abda2dc49a5544e7e0e1e2366bba849222ae9e3a03b1
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/libavfilter/textutils.c" "-DMATCH=#include \"libavutil/time.h\"" "-DAFTER=#include \"libavutil/time_internal.h\"" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/ffbuild/common.mak" "-DMATCH_FILE=${CMAKE_BINARY_DIR}/ep/ffmpeg-rcpatch-match.txt" "-DREPLACE_FILE=${CMAKE_BINARY_DIR}/ep/ffmpeg-rcpatch-replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DPREFIX_DIR=${XER_PREFIX}" "-DLLVM_AR=${XER_TOOLCHAINS}/llvm-project/bin/llvm-ar" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/PrefixLinkAliases.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DSRC=<SOURCE_DIR>" "-DPATCH_DIR=${CMAKE_SOURCE_DIR}/ffmpeg-xersocket" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpFfmpegXerSocket.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/libavfilter/dnn/dnn_backend_tf.c" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/ffmpeg/tfasync_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/ffmpeg/tfasync_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_SOURCE_DIR}/../../cmake/deps/ffmpeg/vf_lcevc.c" "<SOURCE_DIR>/libavfilter/vf_lcevc.c"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/libavformat/libamqp.c" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/ffmpeg/amqp_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/ffmpeg/amqp_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/libavcodec/lcevcdec.c" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/ffmpeg/lcevcd1_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/ffmpeg/lcevcd1_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/libavcodec/lcevcdec.c" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/ffmpeg/lcevcd2_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/ffmpeg/lcevcd2_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
         COMMAND "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/libavfilter/af_asr.c" "-DMATCH_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/ffmpeg/asrfree_match.txt" "-DREPLACE_FILE=${CMAKE_SOURCE_DIR}/../../cmake/deps/ffmpeg/asrfree_replace.txt" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpPatch.cmake"
    CONF --toolchain=msvc --cc=clang-cl --arch=x86_64 --target-os=win64
         --enable-cross-compile
         ${_ff_hostcc}
         ${_ff_hostcflags}
         ${_ff_hostldflags}
         "--extra-version=XERBuild-7.1.1-${XER_YEAR}:${XER_DAY}"
         # clang-cl only honours INCLUDE/LIB on Windows hosts — spell the
         # prefix search paths out so probes work on any host. ffmpeg's
         # msvc flags filter rewrites -L into -libpath: itself.
         "--extra-cflags='-I${_ff_prefix}/include -I${XER_TOOLCHAINS}/cuda/include -DLIBTWOLAME_STATIC'"
         "--extra-ldflags='-L${_ff_prefix}/lib -L${XER_TOOLCHAINS}/cuda/lib/x64'"
         --nm=llvm-nm --ar=llvm-ar --ranlib=llvm-ranlib
         --strip=llvm-strip --x86asmexe=nasm
         --cxx=clang-cl --stdcxx=c++17
         --windres=llvm-windres
         --pkg-config=pkg-config
         --pkg-config-flags=--static
         "--nvcc=${XER_TOOLCHAINS}/llvm-project/bin/clang.exe"
         "--nvccflags='--cuda-path=${XER_TOOLCHAINS}/cuda --cuda-gpu-arch=sm_86 -O2'" --disable-cuda-nvcc --enable-cuda-llvm
         --enable-cuvid --enable-d3d11va --enable-d3d12va
         --enable-dxva2 --enable-ffnvcodec
         --enable-static --disable-shared
         --disable-doc --disable-htmlpages
         --disable-manpages --disable-podpages --disable-txtpages
         --enable-avutil --enable-avcodec --enable-avformat
         --enable-avdevice --enable-avfilter --enable-swscale --enable-swresample
         --enable-zlib --enable-libxml2
         --enable-libx264 --enable-libx265 --enable-libmp3lame
         --enable-libopus --enable-libvorbis
         --enable-libwebp --enable-libaom --enable-libopenjpeg
         --enable-libfreetype --enable-libfontconfig --enable-libharfbuzz
         --enable-libdvdread --enable-libdvdnav --enable-libfribidi
         --enable-libgsm --enable-libgme
         --enable-libkvazaar --enable-liblc3 --enable-liblcevc-dec
         --enable-libplacebo --enable-librubberband
         --enable-librabbitmq --enable-libquirc --enable-libqrencode --enable-libtheora --enable-libshaderc
         --enable-libuavs3d --enable-libxeve --enable-librav1e
         --enable-libdav1d --enable-libsvtav1 --enable-libvvenc --enable-libxevd
         --enable-libopenh264 --enable-libvmaf --enable-libaribcaption
         --enable-libsnappy --enable-lcms2 --enable-libssh --enable-libsrt --enable-librist
         --enable-chromaprint --enable-libfdk-aac --enable-libjxl --enable-libtesseract
         --enable-libass --enable-frei0r --enable-ladspa --enable-libtwolame --enable-libspeex --enable-libshine --enable-libvo-amrwbenc --enable-libilbc --enable-libmodplug --enable-libsoxr --enable-libzimg --enable-libaribb24 --enable-libcelt --enable-libflite --enable-libxvid --enable-libdavs2 --enable-libopencore-amrnb --enable-libopencore-amrwb --enable-lv2 --enable-libvpx --enable-libopenmpt --enable-librtmp --enable-hardcoded-tables --enable-gray
         --enable-libmysofa --enable-libtensorflow
         --enable-opencl --enable-opengl --enable-openssl
         # libnpp dropped: upstream ffmpeg removed all npp filters (nvidia deleted
         # the API in npp 13); nvdec/nvenc are unaffected.
         --enable-pocketsphinx --enable-libvpl
         --enable-nvdec --enable-nvenc
         --enable-gpl --enable-version3 --enable-nonfree
)
ExternalProject_Add_StepDependencies(theora configure libogg)
# archive-name aliases (libvpx.a->vpx.lib, ...) must exist before ffmpeg's
# configure probes run — creating them at superbuild-configure time is a
# cold-build no-op, and pinning them to the ffmpeg PATCH step races the
# library eps (StepDependencies orders configure only). A dedicated step
# with the same dependency closure runs strictly after every library ep.
ExternalProject_Add_Step(ffmpeg linkaliases
    COMMAND "${CMAKE_COMMAND}" "-DPREFIX_DIR=${XER_PREFIX}" "-DLLVM_AR=${XER_TOOLCHAINS}/llvm-project/bin/llvm-ar" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/PrefixLinkAliases.cmake"
    DEPENDEES patch
    DEPENDERS configure
    WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
ExternalProject_Add_StepDependencies(ffmpeg linkaliases
    vpx openmpt zix lv2spec serd sord sratom lilv opencore-amr davs2 xvidcore flite celt zimg soxr libass aribb24 zlib libjpeg-turbo xevd)

# FFmpeg caches pkg-config's static link flags in ffbuild/config.mak.
# Refresh them when Tesseract's metadata changes, even for an existing build.
# copy_if_different keeps no-op installs from forcing another configure.
set(_tess_pc "${CMAKE_BINARY_DIR}/ep/tesseract.pc")
ExternalProject_Add_Step(tesseract export_pc
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "<INSTALL_DIR>/lib/pkgconfig/tesseract.pc" "${_tess_pc}"
    BYPRODUCTS "${_tess_pc}"
    DEPENDEES install)
ExternalProject_Add_StepDependencies(ffmpeg configure "${_tess_pc}")

ExternalProject_Add_StepDependencies(ffmpeg configure
    zlib libxml2 x264 x265 lame opus libogg libvorbis libwebp libaom openjpeg freetype fontconfig harfbuzz SDL2 nv-codec-headers
    fribidi liblc3 rubberband libdvdread libdvdnav
    qrencode quirc gsm libmysofa xeve kvazaar lcevcdec
    pocketsphinx rabbitmq-c gme uavs3d libplacebo rav1e
    opencl-headers opencl-icd-loader libvpl libtensorflow openssl theora shaderc
    dav1d libvmaf librist openh264 svtav1 vvenc xevd aribcaption snappy lcms2
    libssh srt chromaprint fdk-aac brotli highway libjxl leptonica tesseract glslang twolame speex shine vo-amrwbenc ilbc modplug rtmpdump
    vpx openmpt zix lv2spec serd sord sratom lilv opencore-amr davs2 xvidcore flite celt zimg soxr libass aribb24 dlfcn-win32
)


# stdc++.lib stub — ffmpeg's rubberband probe links -lstdc++ unconditionally,
# but the MSVC STL needs no such library; an empty archive satisfies the probe.
set(_stdcpp_stub "${XER_PREFIX}/lib/stdc++.lib")
if(NOT EXISTS "${_stdcpp_stub}")
    file(WRITE "${CMAKE_BINARY_DIR}/stdcpp_stub.c" "void xer_stdcpp_stub(void){}
")
    execute_process(
        COMMAND "${XER_TOOLCHAINS}/llvm-project/bin/clang-cl.exe"
                /nologo /MT "/winsysroot${XER_TOOLCHAINS}/xwin" /c
                "${CMAKE_BINARY_DIR}/stdcpp_stub.c"
                "/Fo${CMAKE_BINARY_DIR}/stdcpp_stub.obj"
        RESULT_VARIABLE _sc_rc OUTPUT_QUIET ERROR_QUIET)
    if(_sc_rc EQUAL 0)
        execute_process(
            COMMAND "${XER_TOOLCHAINS}/llvm-project/bin/llvm-lib.exe"
                    /nologo "/OUT:${_stdcpp_stub}"
                    "${CMAKE_BINARY_DIR}/stdcpp_stub.obj"
            RESULT_VARIABLE _sc_rc OUTPUT_QUIET ERROR_QUIET)
    endif()
endif()

# m.lib / c++.lib stubs — unix-ism references in upstream pkg-config files
# (lcevc -lc++, xeve -lm); the MSVC CRT carries both, empty archives satisfy
# the probe links. z.lib is the -lz spelling of the real zlibstatic.lib.
# compiler-rt 128-bit division builtins — clang-cl lowers __int128 division
# to __udivti3 et al but the MSVC runtime world provides nothing.
set(_rt128_obj "")
if(NOT EXISTS "${XER_PREFIX}/lib/rt128.lib")
    execute_process(
        COMMAND "${XER_TOOLCHAINS}/llvm-project/bin/clang-cl.exe"
                /nologo /MT "/winsysroot${XER_TOOLCHAINS}/xwin" /c
                "${CMAKE_CURRENT_LIST_DIR}/rt128_stub.c"
                "/Fo${CMAKE_BINARY_DIR}/rt128_stub.obj"
        RESULT_VARIABLE _rt_rc OUTPUT_QUIET ERROR_QUIET)
    if(_rt_rc EQUAL 0)
        execute_process(
            COMMAND "${XER_TOOLCHAINS}/llvm-project/bin/llvm-lib.exe"
                    /nologo "/OUT:${XER_PREFIX}/lib/rt128.lib"
                    "${CMAKE_BINARY_DIR}/rt128_stub.obj"
                    OUTPUT_QUIET ERROR_QUIET)
        set(_rt128_obj "${CMAKE_BINARY_DIR}/rt128_stub.obj")
    endif()
endif()
if(EXISTS "${CMAKE_BINARY_DIR}/rt128_stub.obj")
    set(_rt128_obj "${CMAKE_BINARY_DIR}/rt128_stub.obj")
endif()
foreach(_stub m c++)
    set(_stub_lib "${XER_PREFIX}/lib/${_stub}.lib")
    if(NOT EXISTS "${_stub_lib}" AND EXISTS "${CMAKE_BINARY_DIR}/stdcpp_stub.obj")
        execute_process(
            COMMAND "${XER_TOOLCHAINS}/llvm-project/bin/llvm-lib.exe"
                    /nologo "/OUT:${_stub_lib}"
                    "${CMAKE_BINARY_DIR}/stdcpp_stub.obj" ${_rt128_obj}
                    OUTPUT_QUIET ERROR_QUIET)
    endif()
endforeach()
if(NOT EXISTS "${XER_PREFIX}/lib/z.lib" AND EXISTS "${XER_PREFIX}/lib/zlibstatic.lib")
    file(COPY_FILE "${XER_PREFIX}/lib/zlibstatic.lib" "${XER_PREFIX}/lib/z.lib" ONLY_IF_DIFFERENT)
endif()

# pkg-config metadata for the hand-written codec builds — ffmpeg detection
# relies on .pc files the upstreams would have generated themselves.
foreach(pc_name x264 libmp3lame zlib libpng libpng16)
    if(pc_name STREQUAL x264)
        set(pc_lib x264)
        set(pc_desc "H.264 encoder")
        set(pc_ver "0.165")
    elseif(pc_name STREQUAL zlib)
        set(pc_lib zlibstatic)
        set(pc_desc "compression library")
        set(pc_ver "1.3.1")
    elseif(pc_name MATCHES "^libpng")
        set(pc_lib libpng16_static)
        set(pc_desc "PNG reference library")
        set(pc_ver "1.6.44")
    else()
        set(pc_lib mp3lame)
        set(pc_desc "MP3 encoder")
        set(pc_ver "3.100")
    endif()
    file(WRITE "${XER_PREFIX}/lib/pkgconfig/${pc_name}.pc"
        "prefix=${XER_PREFIX}
exec_prefix=\${prefix}
libdir=\${prefix}/lib
includedir=\${prefix}/include

Name: ${pc_name}
Description: ${pc_desc}
Version: ${pc_ver}
Libs: -L\${libdir} -l${pc_lib}
Cflags: -I\${includedir}
")
endforeach()

ep_cmake(SDL2
    GIT https://github.com/libsdl-org/SDL.git
    TAG release-2.30.9
    DEFINES SDL_SHARED=OFF SDL_STATIC=ON SDL_TEST=OFF
)

# libtensorflow — prebuilt C API staged into prefix (the C distribution has
# no buildable upstream; matches the directx-dxc fetch pattern)
add_custom_target(libtensorflow ALL
    COMMAND "${CMAKE_COMMAND}"
        "-DURL=https://storage.googleapis.com/tensorflow/libtensorflow/libtensorflow-cpu-windows-x86_64-2.15.0.zip"
        "-DDEST=${CMAKE_BINARY_DIR}/ep/libtensorflow"
        "-DPREFIX=${XER_PREFIX}"
        -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/FetchTensorflow.cmake"
)

# nv-codec-headers — header-only NVIDIA codec API required by --enable-ffnvcodec
add_custom_target(nv-codec-headers ALL
    COMMAND "${CMAKE_COMMAND}"
        "-DURL=https://github.com/FFmpeg/nv-codec-headers/archive/refs/tags/n11.0.10.3.zip"
        "-DDEST=${CMAKE_BINARY_DIR}/ep/nv-codec-headers"
        "-DPREFIX=${XER_PREFIX}"
        -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/FetchNvCodecHeaders.cmake"
)
# the fetch stages headers only; ffmpeg probes ffnvcodec through pkg-config,
# so synthesize the .pc upstream's `make install` would have emitted.
file(WRITE "${XER_PREFIX}/lib/pkgconfig/ffnvcodec.pc"
"prefix=${XER_PREFIX}
includedir=\${prefix}/include
Name: ffnvcodec
Description: FFmpeg version of Nvidia Codec SDK headers
Version: 11.0.10.3
Cflags: -I\${includedir}
")

# --- wave 7: dawn dependency chain -----------------------------------------

set(XER_EP_SRC "${CMAKE_BINARY_DIR}/ep")

ep_cmake(spirv-headers
    GIT https://github.com/KhronosGroup/SPIRV-Headers.git
    TAG ce4f29cd5a7b810166292fcf2bb0f7fb9918c60e
)

ep_cmake(spirv-tools
    GIT https://github.com/KhronosGroup/SPIRV-Tools.git
    TAG 893d515ff6a15780e0e08702984e839fe3833ddc
    DEFINES SPIRV_SKIP_TESTS=ON SPIRV_WERROR=OFF BUILD_SHARED_LIBS=OFF
            "SPIRV-Headers_SOURCE_DIR=${XER_EP_SRC}/spirv-headers/src/spirv-headers"
            "CMAKE_PREFIX_PATH=${XER_PREFIX}"
)
ExternalProject_Add_StepDependencies(spirv-tools configure spirv-headers)

# glslang — shader compiler needed by dawn tint/spirv path
ep_cmake(glslang
    GIT https://github.com/KhronosGroup/glslang.git
    TAG 727184af0825df5a512d2f59800d6161656605d5
    DEFINES GLSLANG_TESTS=OFF GLSLANG_ENABLE_INSTALL=ON ALLOW_EXTERNAL_SPIRV_TOOLS=ON
            ENABLE_GLSLANG_BINARIES=OFF ENABLE_HLSL=ON
            "CMAKE_PREFIX_PATH=${XER_PREFIX}"
)
# ALLOW_EXTERNAL_SPIRV_TOOLS makes configure find_package(SPIRV-Tools-opt)
# out of the shared prefix — without the ordering a clean build configures
# glslang before spirv-tools installs and dies on ENABLE_OPT.
ExternalProject_Add_StepDependencies(glslang configure spirv-tools)

# webgpu-headers — the webgpu.h api definition dawn implements

# dawn — WebGPU implementation for skia's Graphite/Dawn backend.
# every dependency is cloned by its own superbuild EP (fetch is controlled
# here, never by dawn/depot_tools); dawn consumes them through DAWN_*_DIR
# source paths and never touches the network.

# ---------------------------------------------------------------------------
# gn/automake libraries — wired through the toolchain helper modules.
# These entries are the heavyweights (v8/skia/ffmpeg/icu) and consume the
# system base libraries above instead of their bundled copies.
# ---------------------------------------------------------------------------
# (entries land here as they are validated — see ToolchainGN.cmake /
#  ToolchainAutomake.cmake; base libs are already consumable through
#  ${XER_PREFIX})

# ICU — unicode normalization/collation used by helper/javascript text
# paths. Static only; deps_compat maps ICU::uc/i18n onto the archive.
# ICU's autotools lives in icu4c/source; the MSYS/MSVC host fragment
# (cl/link driver) matches the clang-cl toolchain.
ep_automake(icu
    # The release tarball carries the prebuilt little-endian ICU data archive;
    # the git checkout does not, forcing a fragile host-tool data rebuild.
    URL https://github.com/unicode-org/icu/releases/download/release-77-1/icu4c-77_1-src.tgz
    URL_HASH 588e431f77327c39031ffbb8843c0e3bc122c211374485fa87dc5f3faff24061
    DIR icu/source
    MAKE ${XER_TOOLCHAINS}/perl/c/bin/gmake.exe
    JOBS 1
    PATCH "${CMAKE_COMMAND}" "-DSRC=<SOURCE_DIR>" -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpIcuPatch.cmake"
    PATH_PREPEND "${XER_TOOLCHAINS}/posix" "${XER_TOOLCHAINS}/llvm-project/bin" "${XER_TOOLCHAINS}/gbash/usr/bin"
    ENV "SED='${XER_TOOLCHAINS}/gbash/usr/bin/sed.exe'"
        "AWK='${XER_TOOLCHAINS}/gbash/usr/bin/gawk.exe'"
        "SHELL='${XER_TOOLCHAINS}/posix/sh.exe'"
        "CXXFLAGS='/winsysroot ${XER_TOOLCHAINS}/xwin /MT -fuse-ld=lld -std:c++17'"
    CONF --build=x86_64-pc-mingw32 --host=x86_64-pc-mingw32
         --enable-static --disable-shared
         --disable-tests --disable-samples --disable-extras
         --disable-dyload --with-data-packaging=static
)

# V8 can also be built explicitly with --target v8. Keep its large first
# download opt-in for builds that do not use the JavaScript runtime.
option(XER_FETCH_V8 "Include the V8 monolith in the default dependency build" OFF)
if(CMAKE_HOST_WIN32)
    set(_gn_exe "${XER_TOOLCHAINS}/gn/gn.exe")
    set(_ninja_exe "${XER_TOOLCHAINS}/ninja/ninja.exe")
else()
    set(_gn_exe "${XER_TOOLCHAINS}/gn/gn")
    find_program(_ninja_exe ninja REQUIRED)
endif()

set(_v8_work "${CMAKE_BINARY_DIR}/ep/v8/work")
set(_v8_out "${_v8_work}/v8/out/x64.release")
ExternalProject_Add(v8
    PREFIX "${CMAKE_BINARY_DIR}/ep/v8"
    INSTALL_DIR "${XER_PREFIX}"
    SOURCE_DIR "${_v8_work}/v8"
    DOWNLOAD_COMMAND "${CMAKE_COMMAND}"
        "-DWORK=${_v8_work}"
        "-DDEPOT_TOOLS=${CMAKE_BINARY_DIR}/ep/v8/depot_tools"
        "-DPYTHON_DIR=${XER_TOOLCHAINS}/python/tools"
        "-DPWSH_DIR=${XER_TOOLCHAINS}/powershell"
        "-DREV=refs/branch-heads/12.4"
        -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpV8Fetch.cmake"
    UPDATE_COMMAND ""
    CONFIGURE_COMMAND "${CMAKE_COMMAND}"
        "-DV8_SRC=${_v8_work}/v8"
        "-DOUT=${_v8_out}"
        "-DGN=${_gn_exe}"
        "-DLLVM=${XER_TOOLCHAINS}/llvm-project"
        "-DMSVC_RT=${XER_TOOLCHAINS}/msvcrt"
        "-DSDK=${XER_TOOLCHAINS}/win10sdk"
        "-DSDK_VER=${XER_WINSDK_VER}"
        "-DPREFIX=${XER_PREFIX}"
        "-DPYTHON_DIR=${XER_TOOLCHAINS}/python/tools"
        -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpV8Gen.cmake"
    BUILD_COMMAND "${CMAKE_COMMAND}"
        "-DOUT=${_v8_out}"
        "-DLLVM=${XER_TOOLCHAINS}/llvm-project"
        "-DNINJA=${_ninja_exe}"
        "-DPYTHON_DIR=${XER_TOOLCHAINS}/python/tools"
        -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpV8Build.cmake"
    INSTALL_COMMAND "${CMAKE_COMMAND}"
        "-DV8_SRC=${_v8_work}/v8"
        "-DOUT=${_v8_out}"
        "-DPREFIX=${XER_PREFIX}"
        -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpV8Install.cmake"
    LOG_DOWNLOAD TRUE LOG_CONFIGURE TRUE LOG_BUILD TRUE LOG_INSTALL TRUE
    USES_TERMINAL_DOWNLOAD TRUE USES_TERMINAL_BUILD TRUE
    BUILD_BYPRODUCTS "${_v8_out}/obj/v8_monolith.lib"
)
if(NOT XER_FETCH_V8)
    set_target_properties(v8 PROPERTIES EXCLUDE_FROM_ALL TRUE)
endif()

# Header-only C++ ranges library — installed into the shared prefix.
ep_cmake(range-v3
    GIT https://github.com/ericniebler/range-v3.git
    TAG 0.12.0
    NO_SUBMODULES
    DEFINES RANGE_V3_TESTS=OFF RANGE_V3_EXAMPLES=OFF RANGE_V3_DOCS=OFF
            RANGE_V3_PERF=OFF RANGE_V3_HEADER_CHECKS=OFF
)

# RE2 needs abseil from the shared prefix (CMAKE_PREFIX_PATH reaches it).
ep_cmake(re2
    GIT https://github.com/google/re2.git
    TAG 2024-07-02
    NO_SUBMODULES
    DEFINES RE2_BUILD_TESTING=OFF BUILD_SHARED_LIBS=OFF
            "CMAKE_PREFIX_PATH=${XER_PREFIX}"
)
ExternalProject_Add_StepDependencies(re2 configure abseil)

# OpenSSL — perl Configure emits an nmake makefile for VC-WIN64A; the
# wrapper pins compiler/linker/archiver to the project clang toolchain,
# INCLUDE/LIB to the toolchain sysroots, /MD to /MT.
set(_ossl_env
    "-DPERL_DIR=${XER_TOOLCHAINS}/perl/perl/bin"
    "-DNMAKE_DIR=${XER_TOOLCHAINS}/nmake"
    "-DNASM_DIR=${XER_TOOLCHAINS}/nasm"
    "-DLLVM_BIN=${XER_TOOLCHAINS}/llvm-project/bin"
    "-DMSVC_RT=${XER_TOOLCHAINS}/msvcrt"
    "-DSDK=${XER_TOOLCHAINS}/win10sdk"
    "-DSDK_VER=${XER_WINSDK_VER}"
    "-DXWIN=${XER_TOOLCHAINS}/xwin"
    "-DMSVC_VER=${XER_MSVC_VER}"
    "-DPREFIX=${XER_PREFIX}")
ExternalProject_Add(openssl
    GIT_REPOSITORY https://github.com/openssl/openssl.git
    GIT_TAG openssl-3.5.1
    GIT_SHALLOW TRUE GIT_PROGRESS TRUE
    PREFIX "${CMAKE_BINARY_DIR}/ep/openssl"
    INSTALL_DIR "${XER_PREFIX}"
    UPDATE_COMMAND ""
    CONFIGURE_COMMAND "${CMAKE_COMMAND}" ${_ossl_env}
        "-DSRC=<SOURCE_DIR>" "-DSTEP=configure"
        -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpOpenSSL.cmake"
    BUILD_COMMAND "${CMAKE_COMMAND}" ${_ossl_env}
        "-DSRC=<SOURCE_DIR>" "-DSTEP=build"
        -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpOpenSSL.cmake"
    INSTALL_COMMAND "${CMAKE_COMMAND}" ${_ossl_env}
        "-DSRC=<SOURCE_DIR>" "-DSTEP=install"
        -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpOpenSSL.cmake"
    LOG_DOWNLOAD TRUE LOG_CONFIGURE TRUE LOG_BUILD TRUE LOG_INSTALL TRUE
    USES_TERMINAL_DOWNLOAD TRUE USES_TERMINAL_BUILD TRUE
    BUILD_BYPRODUCTS "<SOURCE_DIR>/libssl.lib"
)

# --- wave 6: application-facing deps required by root find_package ---
add_subdirectory(mve)

# sqlite3 — amalgamation zip + overlay cmake (no upstream build system).
ep_cmake(sqlite3
    URL https://www.sqlite.org/2024/sqlite-amalgamation-3460100.zip
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" -E copy
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/sqlite3/CMakeLists.txt"
            "<SOURCE_DIR>/"
)

# fxdiv / fp16 — header-only math helpers (overlay = install includes only).
ep_cmake(fxdiv
    GIT https://github.com/Maratyszcza/FXdiv.git
    TAG 63058eff77e11aa15bf531df5dd34395ec3017c8
    NO_SUBMODULES
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" -E copy
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/fxdiv/CMakeLists.txt"
            "<SOURCE_DIR>/"
)

ep_cmake(fp16
    GIT https://github.com/Maratyszcza/FP16.git
    TAG 782eea126dc5c755827be751a099eb01826175cf
    NO_SUBMODULES
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" -E copy
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/fp16/CMakeLists.txt"
            "<SOURCE_DIR>/"
)

# pthreadpool — overlay cmake (upstream is confu-style, fetches deps itself);
# fxdiv comes from the prefix.
ep_cmake(pthreadpool
    GIT https://github.com/google/pthreadpool.git
    # Last commit with a native Windows backend (src/windows.c); the
    # executor refactor on main broke Windows (cacheline static_assert).
    TAG 39958dbee7f992bcf37ced23b3adaeeb162a7d54
    NO_SUBMODULES
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" -E copy
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/pthreadpool/CMakeLists.txt"
            "<SOURCE_DIR>/"
    DEFINES "XER_DEPS_PREFIX=${XER_PREFIX}"
)
ExternalProject_Add_StepDependencies(pthreadpool configure fxdiv)

# Eigen3 — header-only linear algebra (config-mode package).
ep_cmake(eigen3
    GIT https://gitlab.com/libeigen/eigen.git
    TAG 3.4.0
    NO_SUBMODULES
    DEFINES CMAKE_POLICY_VERSION_MINIMUM=3.5
)

# cereal — header-only serialization; JUST_INSTALL_CEREAL skips the
# portability-test configure-time compiles.
ep_cmake(cereal
    GIT https://github.com/USCiLab/cereal.git
    TAG v1.3.2
    NO_SUBMODULES
    DEFINES JUST_INSTALL_CEREAL=ON CMAKE_POLICY_VERSION_MINIMUM=3.5
)

# mimalloc — allocator used by async/allocator paths.
ep_cmake(mimalloc
    GIT https://github.com/microsoft/mimalloc.git
    TAG v2.2.4
    NO_SUBMODULES
    DEFINES MI_BUILD_SHARED=OFF MI_BUILD_OBJECT=OFF MI_BUILD_TESTS=OFF
            MI_OVERRIDE=OFF MI_PADDING=OFF
)

# libarchive — tar/zip reader for content/archive.
ep_cmake(libarchive
    GIT https://github.com/libarchive/libarchive.git
    TAG v3.8.1
    NO_SUBMODULES
    DEFINES ENABLE_TEST=OFF ENABLE_CPIO=OFF ENABLE_CAT=OFF ENABLE_TAR=ON
            CMAKE_INSTALL_LIBDIR=lib
            ENABLE_WERROR=OFF ENABLE_OPENSSL=OFF ENABLE_MBEDTLS=OFF
            ENABLE_NETTLE=OFF ENABLE_ICONV=OFF ENABLE_ACL=OFF
            ENABLE_XATTR=OFF ENABLE_ZLIB=ON ENABLE_BZip2=ON
            ENABLE_LZ4=ON ENABLE_LZMA=ON ENABLE_ZSTD=ON
            ENABLE_LIBXML2=ON ENABLE_EXPAT=ON
            "CMAKE_PREFIX_PATH=${XER_PREFIX}"
)
# The optional compression/XML backends are part of XER's universal archive
# reader feature set. Pin them instead of letting a cold ninja schedule decide
# which ones happened to install before libarchive configured.
ExternalProject_Add_StepDependencies(libarchive configure
    zlib bzip2 lz4 xz zstd libxml2 expat)
# Tesseract detects libarchive at configure time, including on a clean build.
ExternalProject_Add_StepDependencies(tesseract configure libarchive)

# pugixml — XML parser for content/s3.
ep_cmake(pugixml
    GIT https://github.com/zeux/pugixml.git
    TAG v1.15
    NO_SUBMODULES
)

# curl — HTTP client; schannel TLS (no openssl ABI leak), prefix zlib/brotli.
ep_cmake(curl
    GIT https://github.com/curl/curl.git
    TAG curl-8_11_1
    NO_SUBMODULES
    DEFINES BUILD_CURL_EXE=OFF CURL_USE_SCHANNEL=ON CURL_USE_LIBPSL=OFF
            CURL_DISABLE_LDAP=ON CURL_DISABLE_LDAPS=ON ENABLE_UNICODE=ON
            USE_NGHTTP2=OFF CURL_USE_LIBSSH2=OFF
            "CMAKE_PREFIX_PATH=${XER_PREFIX}"
)
# zlib/brotli finds are optional in curl's cmake — pin the ordering so the
# compression feature set can't vary with ninja scheduling
ExternalProject_Add_StepDependencies(curl configure zlib brotli)

# ggml — tensor backend for content/ai. CPU backend only, no dl-loading,
# no OpenMP — links clean against the static CRT toolchain.
ep_cmake(ggml
    GIT https://github.com/ggml-org/ggml.git
    TAG v0.9.4
    NO_SUBMODULES
    DEFINES GGML_BUILD_TESTS=OFF GGML_BUILD_EXAMPLES=OFF GGML_NATIVE=OFF
            GGML_BACKEND_DL=OFF GGML_OPENMP=OFF GGML_AVX2=ON
            "CMAKE_PREFIX_PATH=${XER_PREFIX}"
)

# --- wave 7: heavyweight gn/custom builds ---

# mupdf — pdf/xps/cbz renderer for content/pdf. Bundled thirdparty +
# hand-written overlay cmake (upstream has no usable cmake build).
# release tarball: git tags lack thirdparty/ submodules and the pre-generated
# resources (cmaps, icc, fonts) the overlay needs; the -source tarball ships
# them all (the old submodule SHA is unreachable from the official repo).
ep_cmake(mupdf
    URL https://mupdf.com/downloads/archive/mupdf-1.25.6-source.tar.gz
    PATCH PATCH_COMMAND "${CMAKE_COMMAND}" -E copy
            "${CMAKE_SOURCE_DIR}/../../cmake/deps/mupdf/CMakeLists.txt"
            "<SOURCE_DIR>/"
    DEFINES "CMAKE_PREFIX_PATH=${XER_PREFIX}"
)
# The overlay configure uses REQUIRED find_library() calls for the shared
# prefix libraries, so a cold superbuild must install them before mupdf
# configures; otherwise ninja scheduling can configure mupdf first.
ExternalProject_Add_StepDependencies(mupdf configure
    zlib libjpeg-turbo openjpeg jbig2dec freetype)

# skia — 2D graphics for src/ui (ganesh D3D + skottie/svg/pdf modules).
# gn gen pins the project clang-cl toolchain through skia's own args;
# fauxvs/fauxsdk are junction views giving gn the classic VS layout;
# FAUX_VC_VER must match the dir name Install.ps1 creates under
# toolchains/fauxvs/VC/Tools/MSVC/ ($FauxVcVer).
set(FAUX_VC_VER "14.44.35207")
set(_skia_work "${CMAKE_BINARY_DIR}/ep/skia/work")
set(_skia_out "${_skia_work}/skia/out/xer")
set(_skia_env
    "-DSKIA_SRC=${_skia_work}/skia"
    "-DOUT=${_skia_out}"
    "-DGN=${_gn_exe}"
    "-DNINJA=${_ninja_exe}"
    "-DLLVM=${XER_TOOLCHAINS}/llvm-project"
    "-DPYTHON_DIR=${XER_TOOLCHAINS}/python/tools"
    "-DFAUX_VS=${XER_TOOLCHAINS}/fauxvs"
    "-DVC_VER=${FAUX_VC_VER}"
    "-DFAUX_SDK=${XER_TOOLCHAINS}/fauxsdk"
    "-DSDK_VER=${XER_WINSDK_VER}"
    "-DPREFIX=${XER_PREFIX}")
ExternalProject_Add(skia
    PREFIX "${CMAKE_BINARY_DIR}/ep/skia"
    INSTALL_DIR "${XER_PREFIX}"
    SOURCE_DIR "${_skia_work}/skia"
    DOWNLOAD_COMMAND
        "${CMAKE_COMMAND}" -E make_directory "${_skia_work}/skia"
    COMMAND
        git -C "${_skia_work}/skia" init
    COMMAND
        git -C "${_skia_work}/skia" remote add origin
            https://skia.googlesource.com/skia.git
    COMMAND
        git -C "${_skia_work}/skia" fetch --depth 1 origin
            fe4aaabb3deae04881f91bbd0141f91537411ee1
    COMMAND
        git -C "${_skia_work}/skia" checkout FETCH_HEAD
    UPDATE_COMMAND ""
    PATCH_COMMAND ""
    CONFIGURE_COMMAND "${CMAKE_COMMAND}" ${_skia_env}
        -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpSkiaGen.cmake"
    BUILD_COMMAND "${CMAKE_COMMAND}" ${_skia_env}
        -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpSkiaBuild.cmake"
    INSTALL_COMMAND "${CMAKE_COMMAND}" ${_skia_env}
        -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpSkiaInstall.cmake"
    LOG_DOWNLOAD TRUE LOG_CONFIGURE TRUE LOG_BUILD TRUE LOG_INSTALL TRUE
    USES_TERMINAL_DOWNLOAD TRUE USES_TERMINAL_CONFIGURE TRUE
    USES_TERMINAL_BUILD TRUE
    BUILD_BYPRODUCTS "${_skia_out}/skia.lib"
)
# EpSkiaGen enables skia_use_system_* and copies/aliases prefix archives,
# so cold builds must finish these libraries before skia configures.
ExternalProject_Add_StepDependencies(skia configure
    zlib libpng libjpeg-turbo libwebp expat freetype harfbuzz bzip2 brotli)

# ---- Chromium / CEF (from source, pinned, split EPs) ----------------------
# Two separate ExternalProjects mirroring how the pieces actually layer:
#   chromium  source provisioning — depot_tools, shallow pinned chromium,
#             gclient DEPS sync, prefix-library unbundle shims, hooks.
#             Chromium links the XER prefix libraries (zlib/png/jpeg/webp/
#             xml/brotli/freetype/harfbuzz) instead of vendored copies where
#             the shims apply; the remainder self-hosts inside the tree.
#   cef       pinned cef overlaid into the tree, patchset + gn + ninja with
#             is_component_build=true so base/media/blink/content ship as
#             split dlls under libcef, then minimal distrib + install:
#             headers -> include/chromium, runtime -> opt/cef.
# First sync downloads ~30GB and the cold build needs ~100GB scratch — every
# phase resumes cleanly, so a network drop never restarts from zero.
if(WIN32)
    set(XER_CEF_BRANCH "8078")
    set(XER_CEF_COMMIT "6028375a4532fb89d23b58635f5c0d3a82c93959")
    set(XER_CHROMIUM_COMMIT "refs/tags/156.0.8078.96")
    set(XER_DEPOT_TOOLS_PIN "132599ebbd8d22d1b1bd5ea703a6d3bc493edd71")

    set(_chromium_work "${CMAKE_BINARY_DIR}/ep/chromium/work")
    set(_chromium_env
        "-DWORK=${_chromium_work}"
        "-DCHROMIUM_TAG=${XER_CHROMIUM_COMMIT}"
        "-DDEPOT_TOOLS_PIN=${XER_DEPOT_TOOLS_PIN}"
        "-DPREFIX=${XER_PREFIX}")
    # Out of ALL, like v8: a plain superbuild (CI, releases) must not pull a
    # 30 GB checkout. Build with --target chromium / --target cef.
    ExternalProject_Add(chromium
        EXCLUDE_FROM_ALL TRUE
        SOURCE_DIR "${_chromium_work}"
        DOWNLOAD_COMMAND "${CMAKE_COMMAND}" -E make_directory "${_chromium_work}"
        UPDATE_COMMAND ""
        PATCH_COMMAND ""
        CONFIGURE_COMMAND "${CMAKE_COMMAND}" ${_chromium_env}
            -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpChromiumSync.cmake"
        BUILD_COMMAND "${CMAKE_COMMAND}" ${_chromium_env}
            -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpChromiumPatch.cmake"
        INSTALL_COMMAND ""
        LOG_CONFIGURE TRUE LOG_BUILD TRUE
        USES_TERMINAL_CONFIGURE TRUE USES_TERMINAL_BUILD TRUE
    )

    set(_cef_work "${CMAKE_BINARY_DIR}/ep/cef/work")
    set(_cef_env
        "-DWORK=${_cef_work}"
        "-DCHROMIUM_WORK=${_chromium_work}"
        "-DCEF_BRANCH=${XER_CEF_BRANCH}"
        "-DCEF_COMMIT=${XER_CEF_COMMIT}"
        "-DCHROMIUM_COMMIT=${XER_CHROMIUM_COMMIT}"
        "-DPYTHON=${XER_TOOLCHAINS}/python/tools/python.exe"
        "-DPREFIX=${XER_PREFIX}")
    ExternalProject_Add(cef
        EXCLUDE_FROM_ALL TRUE
        SOURCE_DIR "${_cef_work}"
        DOWNLOAD_COMMAND "${CMAKE_COMMAND}" -E make_directory "${_cef_work}"
        UPDATE_COMMAND ""
        PATCH_COMMAND ""
        CONFIGURE_COMMAND "${CMAKE_COMMAND}" ${_cef_env}
            -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpCefOverlay.cmake"
        BUILD_COMMAND "${CMAKE_COMMAND}" ${_cef_env}
            -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpCefBuild.cmake"
        INSTALL_COMMAND "${CMAKE_COMMAND}" ${_cef_env}
            -P "${CMAKE_SOURCE_DIR}/../../cmake/deps/EpCefInstall.cmake"
        DEPENDS chromium
        LOG_CONFIGURE TRUE LOG_BUILD TRUE LOG_INSTALL TRUE
        USES_TERMINAL_CONFIGURE TRUE USES_TERMINAL_BUILD TRUE
    )
endif()
