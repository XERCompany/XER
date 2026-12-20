include(${CMAKE_CURRENT_LIST_DIR}/EpCleanPath.cmake)
# EpOpenSSL.cmake — OpenSSL build step driven from ExternalProject.
#
#   cmake -DSTEP=configure|build|install -DSRC=<openssl checkout>
#         -DPERL_DIR=<gbash usr/bin> -DNMAKE_DIR=<toolchains/nmake>
#         -DNASM_DIR=<toolchains/nasm> -DLLVM_BIN=<llvm-project/bin>
#         -DMSVC_RT=<toolchains/msvcrt> -DSDK=<toolchains/win10sdk>
#         -DSDK_VER=10.0.22621 -DPREFIX=<third_party/prefix>
#         -P EpOpenSSL.cmake
#
# OpenSSL's own Configure emits an nmake makefile for VC-WIN64A; the
# compiler/linker/archiver are overridden onto the project clang toolchain
# (clang-cl + lld-link + llvm-lib), INCLUDE/LIB point at the toolchain
# sysroots, and /MD is rewritten to /MT to match the static CRT.

if(NOT SRC OR NOT STEP)
    message(FATAL_ERROR "EpOpenSSL: SRC and STEP required")
endif()
if(NOT SDK_VER)
    set(SDK_VER "10.0.22621")
endif()

file(TO_CMAKE_PATH "${MSVC_RT}" _msvcrt)
file(TO_CMAKE_PATH "${SDK}" _sdkroot)

set(ENV{PATH} "${NMAKE_DIR}${XER_HOST_PATHSEP}${NASM_DIR}${XER_HOST_PATHSEP}${LLVM_BIN}${XER_HOST_PATHSEP}${PERL_DIR}${XER_HOST_PATHSEP}${XER_EP_PATH_TAIL}")
set(ENV{TMP} "C:/tmp")
set(ENV{TEMP} "C:/tmp")
set(ENV{INCLUDE}
    "${_msvcrt}/include;${_sdkroot}/include/${SDK_VER}/ucrt;${_sdkroot}/include/${SDK_VER}/um;${_sdkroot}/include/${SDK_VER}/shared;${_sdkroot}/include/${SDK_VER}/winrt")
set(ENV{LIB}
    "${_msvcrt}/lib/x64;${_sdkroot}/lib/${SDK_VER}/ucrt/x64;${_sdkroot}/lib/${SDK_VER}/um/x64")

if(STEP STREQUAL "configure")
    if(CMAKE_HOST_UNIX)
        # no win32 perl/nmake on a linux build host — the mingw64 target
        # drives a GNU-make build instead. The compiler is clang in gnu
        # driver mode targeting the MSVC ABI (same trick as libvpx), so the
        # objects link with the clang-cl/lld-link toolchain everything uses.
        file(GLOB _clang_res "${LLVM_BIN}/../lib/clang/*/include")
        list(GET _clang_res 0 _clang_res)
        set(_ccwrap "${SRC}/xer-cc.sh")
        # single-line shell command — openssl's makefile passes the wrapper
        # as 'CC=sh <script>' and any newline would split the invocation.
        # headers/libs come from the xwin extraction layout (the msvcrt /
        # win10sdk restructure only exists on the provisioned windows CI).
        file(WRITE "${_ccwrap}"
            "#!/bin/sh\n"
            "exec \"${LLVM_BIN}/clang\" --target=x86_64-pc-windows-msvc"
            " -nostdinc"
            " -I\"${_clang_res}\""
            " -I\"${XWIN}/VC/Tools/MSVC/${MSVC_VER}/include\""
            " -I\"${XWIN}/Windows Kits/10/Include/${SDK_VER}/ucrt\""
            " -I\"${XWIN}/Windows Kits/10/Include/${SDK_VER}/um\""
            " -I\"${XWIN}/Windows Kits/10/Include/${SDK_VER}/shared\""
            " -Wno-everything -fuse-ld=lld"
            " -L\"${XWIN}/VC/Tools/MSVC/${MSVC_VER}/lib/x64\""
            " -L\"${XWIN}/Windows Kits/10/Lib/${SDK_VER}/ucrt/x64\""
            " -L\"${XWIN}/Windows Kits/10/Lib/${SDK_VER}/um/x64\""
            " \"\$@\"\n")
        execute_process(COMMAND chmod +x "${_ccwrap}")
        message(STATUS "EpOpenSSL: perl Configure mingw64 (gnu-clang cross)")
        execute_process(
            COMMAND perl Configure mingw64
                    "--prefix=${PREFIX}" "--openssldir=${PREFIX}/ssl"
                    no-shared no-tests no-docs no-module no-apps
                    "CC=sh ${_ccwrap}" "AR=llvm-ar" "RANLIB=llvm-ranlib" "NM=llvm-nm"
            WORKING_DIRECTORY "${SRC}"
            RESULT_VARIABLE _rc)
    else()
        message(STATUS "EpOpenSSL: perl Configure VC-WIN64A")
        execute_process(
            COMMAND "${PERL_DIR}/perl.exe" Configure VC-WIN64A
                    "--prefix=${PREFIX}" "--openssldir=${PREFIX}/ssl"
                    no-shared no-tests no-docs no-module
                    "CC=clang-cl" "LD=lld-link" "AR=llvm-lib"
            WORKING_DIRECTORY "${SRC}"
            RESULT_VARIABLE _rc)
    endif()
    if(NOT _rc EQUAL 0)
        message(FATAL_ERROR "EpOpenSSL: Configure failed (${_rc})")
    endif()
    # static CRT + no debug info (PDB paths would only warn consumers).
    # the nmake makefile is 'makefile' lowercase while the mingw one is
    # capital-M Makefile — and the /MD rewrite is meaningless for it anyway.
    if(CMAKE_HOST_UNIX)
        set(_ossl_mkfile "${SRC}/Makefile")
    else()
        set(_ossl_mkfile "${SRC}/makefile")
    endif()
    file(READ "${_ossl_mkfile}" _mk)
    string(REPLACE "/MD" "/MT" _mk "${_mk}")
    string(REGEX REPLACE "/Zi[^ \t\n]*" "" _mk "${_mk}")
    string(REGEX REPLACE "/Fd[^ \t\n]*" "" _mk "${_mk}")
    file(WRITE "${_ossl_mkfile}" "${_mk}")
    message(STATUS "EpOpenSSL: configured")
elseif(STEP STREQUAL "build")
    if(CMAKE_HOST_UNIX)
        message(STATUS "EpOpenSSL: make build_libs")
        execute_process(
            COMMAND make -j8 build_libs
            WORKING_DIRECTORY "${SRC}"
            RESULT_VARIABLE _rc)
        if(NOT _rc EQUAL 0)
            message(FATAL_ERROR "EpOpenSSL: make failed (${_rc})")
        endif()
        # the mingw target emits unix archive names — the install step and
        # every consumer expect the MSVC spellings.
        foreach(_a libssl libcrypto)
            if(EXISTS "${SRC}/${_a}.a" AND NOT EXISTS "${SRC}/${_a}.lib")
                file(COPY_FILE "${SRC}/${_a}.a" "${SRC}/${_a}.lib" ONLY_IF_DIFFERENT)
            endif()
        endforeach()
    else()
        message(STATUS "EpOpenSSL: nmake build_libs")
        execute_process(
            COMMAND "${NMAKE_DIR}/nmake.exe" /f makefile build_libs
            WORKING_DIRECTORY "${SRC}"
            RESULT_VARIABLE _rc)
        if(NOT _rc EQUAL 0)
            message(FATAL_ERROR "EpOpenSSL: nmake failed (${_rc})")
        endif()
    endif()
elseif(STEP STREQUAL "install")
    foreach(_lib libcrypto.lib libssl.lib)
        if(NOT EXISTS "${SRC}/${_lib}")
            message(FATAL_ERROR "EpOpenSSL: ${_lib} missing")
        endif()
        file(INSTALL "${SRC}/${_lib}" DESTINATION "${PREFIX}/lib")
    endforeach()
    file(INSTALL "${SRC}/include/openssl"
        DESTINATION "${PREFIX}/include"
        FILES_MATCHING PATTERN "*.h")
    # ffmpeg's fallback probe links -lssl/-lcrypto — spellings the nmake
    # output names do not cover; publish aliases.
    foreach(_pair "libssl.lib:ssl.lib" "libcrypto.lib:crypto.lib")
        string(REPLACE ":" ";" _pp "${_pair}")
        list(GET _pp 0 _src_name)
        list(GET _pp 1 _dst_name)
        if(NOT EXISTS "${PREFIX}/lib/${_dst_name}")
            file(COPY_FILE "${PREFIX}/lib/${_src_name}" "${PREFIX}/lib/${_dst_name}" ONLY_IF_DIFFERENT)
        endif()
    endforeach()
    # no .pc generation in the nmake build — synthesize so the pkg-config
    # probe path works too.
    if(NOT EXISTS "${PREFIX}/lib/pkgconfig/openssl.pc")
        file(MAKE_DIRECTORY "${PREFIX}/lib/pkgconfig")
        file(WRITE "${PREFIX}/lib/pkgconfig/openssl.pc"
            "prefix=${PREFIX}
"
            "libdir=\${prefix}/lib
"
            "includedir=\${prefix}/include
"
            "
"
            "Name: openssl
"
            "Description: Secure Sockets Layer and cryptography libraries
"
            "Version: 3.5.1
"
            "Libs: -L\${libdir} -lssl -lcrypto
"
            "Libs.private: -lws2_32 -lgdi32 -lcrypt32 -ladvapi32 -luser32
"
            "Cflags: -I\${includedir}
")
        # upstream ships per-library pcs too — consumers like srt put
        # 'libcrypto' in their Requires.private.
        foreach(_part ssl crypto)
            file(WRITE "${PREFIX}/lib/pkgconfig/lib${_part}.pc"
                "prefix=${PREFIX}
"
                "libdir=\${prefix}/lib
"
                "includedir=\${prefix}/include
"
                "
"
                "Name: lib${_part}
"
                "Description: openssl ${_part} library
"
                "Version: 3.5.1
"
                "Libs: -L\${libdir} -l${_part}
"
                "Libs.private: -lws2_32 -lgdi32 -lcrypt32 -ladvapi32 -luser32
"
                "Cflags: -I\${includedir}
")
        endforeach()
    endif()
    message(STATUS "EpOpenSSL: installed to ${PREFIX}")
else()
    message(FATAL_ERROR "EpOpenSSL: unknown STEP ${STEP}")
endif()
