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
    message(STATUS "EpOpenSSL: perl Configure VC-WIN64A")
    execute_process(
        COMMAND "${PERL_DIR}/perl.exe" Configure VC-WIN64A
                "--prefix=${PREFIX}" "--openssldir=${PREFIX}/ssl"
                no-shared no-tests no-docs no-module
                "CC=clang-cl" "LD=lld-link" "AR=llvm-lib"
        WORKING_DIRECTORY "${SRC}"
        RESULT_VARIABLE _rc)
    if(NOT _rc EQUAL 0)
        message(FATAL_ERROR "EpOpenSSL: Configure failed (${_rc})")
    endif()
    # static CRT + no debug info (PDB paths would only warn consumers).
    file(READ "${SRC}/makefile" _mk)
    string(REPLACE "/MD" "/MT" _mk "${_mk}")
    string(REGEX REPLACE "/Zi[^ \t\n]*" "" _mk "${_mk}")
    string(REGEX REPLACE "/Fd[^ \t\n]*" "" _mk "${_mk}")
    file(WRITE "${SRC}/makefile" "${_mk}")
    message(STATUS "EpOpenSSL: configured")
elseif(STEP STREQUAL "build")
    message(STATUS "EpOpenSSL: nmake build_libs")
    execute_process(
        COMMAND "${NMAKE_DIR}/nmake.exe" /f makefile build_libs
        WORKING_DIRECTORY "${SRC}"
        RESULT_VARIABLE _rc)
    if(NOT _rc EQUAL 0)
        message(FATAL_ERROR "EpOpenSSL: nmake failed (${_rc})")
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
            "Libs.private: -lws2_32 -lgdi32 -lcrypt32
"
            "Cflags: -I\${includedir}
")
    endif()
    message(STATUS "EpOpenSSL: installed to ${PREFIX}")
else()
    message(FATAL_ERROR "EpOpenSSL: unknown STEP ${STEP}")
endif()
