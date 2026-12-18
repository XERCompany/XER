# Audio/video/imaging codec libraries mirrored into the Android NDK prefix.
# CUDA, hardware-GPU vendor SDKs, VST hosting, and Windows-only shim libraries
# are intentionally absent from the Android matrix.

xer_android_cmake_dep(libzmq
    GIT https://github.com/zeromq/libzmq.git
    TAG v4.3.5
    DEFINES BUILD_TESTS=OFF WITH_PERF_TOOL=OFF ENABLE_CPACK=OFF
            BUILD_SHARED=OFF BUILD_STATIC=ON ZMQ_BUILD_TESTS=OFF
            CMAKE_POLICY_VERSION_MINIMUM=3.5
)

xer_android_cmake_dep(x265
    GIT https://bitbucket.org/multicoreware/x265_git.git
    TAG 4.1
    SOURCE_SUBDIR source
    PATCH "${CMAKE_COMMAND}" "-DSOURCE_DIR=<SOURCE_DIR>/source" -P "${CMAKE_CURRENT_LIST_DIR}/cmake/PatchOldCMakePolicies.cmake"
    DEFINES ENABLE_SHARED=OFF ENABLE_CLI=OFF ENABLE_TESTS=OFF ENABLE_ASSEMBLY=OFF
            CMAKE_POLICY_VERSION_MINIMUM=3.5
)

xer_android_autotools_dep(x264
    GIT https://code.videolan.org/videolan/x264.git
    TAG master
    EXTRA_ARGS --enable-static --disable-cli --disable-asm --disable-opencl --bit-depth=all
)

xer_android_cmake_dep(libyuv
    GIT https://chromium.googlesource.com/libyuv/libyuv
    TAG main
    PATCH "${CMAKE_COMMAND}" -E copy
          "${CMAKE_CURRENT_LIST_DIR}/overlays/libyuv/CMakeLists.txt"
          "<SOURCE_DIR>/CMakeLists.txt"
)

xer_android_cmake_dep(mpg123
    URL https://www.mpg123.de/download/mpg123-1.32.7.tar.bz2
    SOURCE_SUBDIR ports/cmake
    DEFINES BUILD_LIBOUT123=OFF BUILD_PROGRAMS=OFF WITH_AUDIO=OFF
)

xer_android_cmake_dep(libdeflate
    GIT https://github.com/ebiggers/libdeflate.git
    TAG v1.24
    DEFINES LIBDEFLATE_BUILD_SHARED_LIB=OFF LIBDEFLATE_BUILD_GZIP=OFF
            LIBDEFLATE_BUILD_TESTS=OFF
)

xer_android_cmake_dep(openjpeg
    GIT https://github.com/uclouvain/openjpeg.git
    TAG v2.5.3
    DEFINES BUILD_CODEC=OFF BUILD_TESTING=OFF BUILD_SHARED_LIBS=OFF
            CMAKE_POLICY_VERSION_MINIMUM=3.5
)

if(XER_ANDROID_ARCH MATCHES "^x86")
    set(XER_OJPH_INTEL_SIMD ON)
    set(XER_OJPH_SIMD_FLAGS "-mssse3 -mavx2")
    set(XER_FFTW_AVX2 ON)
else()
    set(XER_OJPH_INTEL_SIMD OFF)
    set(XER_OJPH_SIMD_FLAGS "")
    set(XER_FFTW_AVX2 OFF)
endif()

xer_android_cmake_dep(openjph
    GIT https://github.com/aous72/OpenJPH.git
    TAG 0.21.4
    DEFINES "CMAKE_CXX_FLAGS=${XER_OJPH_SIMD_FLAGS}"
            OJPH_ENABLE_INTEL_SIMD=${XER_OJPH_INTEL_SIMD}
            BUILD_TESTING=OFF OJPH_ENABLE_TIFF_SUPPORT=OFF OJPH_BUILD_EXECUTABLES=OFF
)

xer_android_cmake_dep(fftw3
    URL https://www.fftw.org/fftw-3.3.10.tar.gz
    DEFINES BUILD_TESTS=OFF DISABLE_FORTRAN=ON ENABLE_AVX2=${XER_FFTW_AVX2}
            ENABLE_FLOAT=ON CMAKE_POLICY_VERSION_MINIMUM=3.5
)

xer_android_cmake_dep(assimp
    GIT https://github.com/assimp/assimp.git
    TAG v5.4.3
    DEFINES ASSIMP_BUILD_TESTS=OFF ASSIMP_BUILD_ASSIMP_TOOLS=OFF
            ASSIMP_BUILD_SAMPLES=OFF ASSIMP_BUILD_ZLIB=OFF
            ASSIMP_WARNINGS_AS_ERRORS=OFF BUILD_SHARED_LIBS=OFF
            ASSIMP_HUNTER_ENABLED=OFF
            "CMAKE_PREFIX_PATH=${XER_NATIVE_PREFIX}" "ZLIB_ROOT=${XER_NATIVE_PREFIX}"
)
ExternalProject_Add_StepDependencies(assimp configure zlib pugixml)

xer_android_cmake_dep(libaom
    GIT https://aomedia.googlesource.com/aom
    TAG v3.12.0
    DEFINES ENABLE_TESTS=0 ENABLE_DOCS=0 ENABLE_EXAMPLES=0 ENABLE_TOOLS=0
            CONFIG_AV1_ENCODER=1 CONFIG_AV1_DECODER=1 ENABLE_NASM=0
            CONFIG_RUNTIME_CPU_DETECT=1
)

xer_android_cmake_dep(libavif
    GIT https://github.com/AOMediaCodec/libavif.git
    TAG v1.2.0
    DEFINES AVIF_CODEC_AOM=ON AVIF_LIBYUV=OFF AVIF_CODEC_DAV1D=OFF
            AVIF_BUILD_TESTS=OFF AVIF_BUILD_APPS=OFF AVIF_BUILD_SHARED_LIBS=OFF
            "CMAKE_PREFIX_PATH=${XER_NATIVE_PREFIX}"
)
ExternalProject_Add_StepDependencies(libavif configure libaom libjpeg-turbo libpng zlib)

# Document and camera/image format libraries from the desktop matrix.
xer_android_cmake_dep(jxrlib
    GIT https://github.com/4creators/jxrlib.git
    TAG master
    PATCH "${CMAKE_COMMAND}" -E copy
          "${CMAKE_CURRENT_LIST_DIR}/overlays/jxrlib/CMakeLists.txt"
          "<SOURCE_DIR>/CMakeLists.txt"
          COMMAND "${CMAKE_COMMAND}" -E copy
          "${CMAKE_CURRENT_LIST_DIR}/overlays/jxrlib/jxr_android_shim.h"
          "<SOURCE_DIR>/jxr_android_shim.h"
)

xer_android_cmake_dep(jbig2dec
    GIT https://github.com/ArtifexSoftware/jbig2dec.git
    TAG 0.20
    PATCH "${CMAKE_COMMAND}" -E copy
          "${CMAKE_CURRENT_LIST_DIR}/overlays/jbig2dec/CMakeLists.txt"
          "<SOURCE_DIR>/CMakeLists.txt"
)

xer_android_cmake_dep(libraw
    GIT https://github.com/LibRaw/LibRaw.git
    TAG 0.21.3
    PATCH "${CMAKE_COMMAND}" -E copy
          "${CMAKE_CURRENT_LIST_DIR}/overlays/libraw/CMakeLists.txt"
          "<SOURCE_DIR>/CMakeLists.txt"
)
ExternalProject_Add_StepDependencies(libraw configure zlib libjpeg-turbo libwebp zstd xz)

xer_android_cmake_dep(mupdf
    URL https://mupdf.com/downloads/archive/mupdf-1.25.6-source.tar.gz
    PATCH "${CMAKE_COMMAND}" -E copy
          "${CMAKE_CURRENT_LIST_DIR}/overlays/mupdf/CMakeLists.txt"
          "<SOURCE_DIR>/CMakeLists.txt"
    DEFINES "CMAKE_PREFIX_PATH=${XER_NATIVE_PREFIX}"
)
ExternalProject_Add_StepDependencies(mupdf configure
    zlib libjpeg-turbo openjpeg jbig2dec freetype)
