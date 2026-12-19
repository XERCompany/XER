# Configure the XER-patched FFmpeg tree for one Android ABI.
foreach(required SOURCE_DIR BINARY_DIR PREFIX LLVM_BIN COMPILER_TRIPLE HOST_TRIPLE API ARCH)
    if(NOT ${required})
        message(FATAL_ERROR "ConfigureFfmpegAndroid: ${required} is required")
    endif()
endforeach()
file(MAKE_DIRECTORY "${BINARY_DIR}")
if(EXISTS "${BINARY_DIR}/config.mak" OR EXISTS "${BINARY_DIR}/ffbuild/config.mak")
    message(STATUS "ConfigureFfmpegAndroid: already configured")
    return()
endif()
set(_cc "${LLVM_BIN}/${COMPILER_TRIPLE}${API}-clang")
set(_cxx "${LLVM_BIN}/${COMPILER_TRIPLE}${API}-clang++")
foreach(tool IN ITEMS "${_cc}" "${_cxx}" "${LLVM_BIN}/llvm-ar" "${LLVM_BIN}/llvm-ranlib" "${LLVM_BIN}/llvm-nm" "${LLVM_BIN}/llvm-strip")
    if(NOT EXISTS "${tool}")
        message(FATAL_ERROR "ConfigureFfmpegAndroid: missing NDK tool ${tool}")
    endif()
endforeach()
set(_arch_args)
if(ARCH STREQUAL "x86" OR ARCH STREQUAL "x86_64")
    find_program(_nasm nasm)
    if(_nasm)
        list(APPEND _arch_args "--x86asmexe=${_nasm}")
    else()
        list(APPEND _arch_args "--disable-x86asm")
    endif()
endif()
find_program(_pkg_config NAMES pkg-config pkgconf REQUIRED)
execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env
        "PKG_CONFIG_PATH=${PREFIX}/lib/pkgconfig"
        "PKG_CONFIG_LIBDIR=${PREFIX}/lib/pkgconfig"
        sh "${SOURCE_DIR}/configure"
        "--prefix=${PREFIX}"
        "--cross-prefix=${LLVM_BIN}/llvm-"
        "--sysroot=${SYSROOT}"
        "--cc=${_cc}"
        "--cxx=${_cxx}"
        "--ld=${_cc}"
        "--ar=${LLVM_BIN}/llvm-ar"
        "--ranlib=${LLVM_BIN}/llvm-ranlib"
        "--nm=${LLVM_BIN}/llvm-nm"
        "--strip=${LLVM_BIN}/llvm-strip"
        "--arch=${ARCH}"
        --target-os=android
        --enable-cross-compile
        --enable-static --disable-shared
        --disable-programs --disable-doc --disable-debug --enable-pic
        --enable-optimizations
        --enable-avutil --enable-avcodec --enable-avformat
        --enable-avdevice --enable-avfilter --enable-swscale --enable-swresample
        --enable-postproc
        --enable-zlib --enable-libxml2 --enable-openssl
        --enable-libx264 --enable-libx265 --enable-libmp3lame
        --enable-libopus --enable-libvorbis
        --enable-libwebp --enable-libaom --enable-libopenjpeg
        --enable-libfreetype --enable-libfontconfig --enable-libharfbuzz
        --enable-jni --enable-mediacodec
        --disable-vulkan
        --enable-gpl --enable-version3
        "--extra-cflags=-O2 -fPIC -I${PREFIX}/include"
        "--extra-ldflags=-L${PREFIX}/lib -lm"
        "--pkg-config=${_pkg_config}"
        "--pkg-config-flags=--static"
        ${_arch_args}
    WORKING_DIRECTORY "${BINARY_DIR}"
    RESULT_VARIABLE _rc
)
if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "ConfigureFfmpegAndroid: configure failed (${_rc})")
endif()
