# Core portability/compression/serialization libraries mirrored from
# tools/build-deps/CMakeLists.txt and cross-compiled with the Android NDK.

xer_android_cmake_dep(zlib
    GIT https://github.com/madler/zlib.git
    TAG v1.3.1
    PATCH "${CMAKE_COMMAND}" "-DFILE=<SOURCE_DIR>/zconf.h.cmakein"
          "-DMATCH=#ifdef HAVE_UNISTD_H" "-DREPLACE=#if HAVE_UNISTD_H"
          -P "${XER_REPO}/cmake/deps/EpPatch.cmake"
)
# Upstream zlib always installs a shared object beside libz.a. prefix-native is
# a static archive collection, so drop the shared artifacts immediately after
# install and downstream CMake probes cannot select them accidentally.
set(_xer_remove_zlib_shared "${CMAKE_BINARY_DIR}/RemoveZlibShared.cmake")
file(WRITE "${_xer_remove_zlib_shared}"
"file(GLOB _shared \"${XER_NATIVE_PREFIX}/lib/libz.so*\")\n"
"foreach(_f IN LISTS _shared)\n file(REMOVE \"\${_f}\")\nendforeach()\n"
"set(_zconf \"${XER_NATIVE_PREFIX}/include/zconf.h\")\n"
"if(EXISTS \"\${_zconf}\")\n"
" file(READ \"\${_zconf}\" _content)\n"
" string(REPLACE \"#if HAVE_UNISTD_H\" \"#if defined(HAVE_UNISTD_H) || defined(Z_HAVE_UNISTD_H)\" _content \"\${_content}\")\n"
" file(WRITE \"\${_zconf}\" \"\${_content}\")\n"
"endif()\n")
ExternalProject_Add_Step(zlib strip-shared
    COMMAND "${CMAKE_COMMAND}" "-DPREFIX=${XER_NATIVE_PREFIX}" -P "${CMAKE_CURRENT_LIST_DIR}/cmake/ZlibPostInstall.cmake"
    DEPENDEES install)

xer_android_cmake_dep(fmt
    GIT https://github.com/fmtlib/fmt.git
    TAG 11.2.0
    DEFINES FMT_DOC=OFF FMT_TEST=OFF
)

xer_android_cmake_dep(jsoncpp
    GIT https://github.com/open-source-parsers/jsoncpp.git
    TAG 1.9.6
    DEFINES JSONCPP_WITH_TESTS=OFF JSONCPP_WITH_POST_BUILD_UNITTEST=OFF
            JSONCPP_WITH_PKGCONFIG_SUPPORT=OFF
)

xer_android_cmake_dep(libpng
    GIT https://github.com/pnggroup/libpng.git
    TAG v1.6.47
    DEFINES PNG_TESTS=OFF PNG_SHARED=OFF "ZLIB_ROOT=${XER_NATIVE_PREFIX}"
)
ExternalProject_Add_StepDependencies(libpng configure zlib)

xer_android_cmake_dep(libjpeg-turbo
    GIT https://github.com/libjpeg-turbo/libjpeg-turbo.git
    TAG 3.1.1
    DEFINES ENABLE_SHARED=OFF WITH_SIMD=ON
)

xer_android_cmake_dep(zstd
    GIT https://github.com/facebook/zstd.git
    TAG v1.5.7
    SOURCE_SUBDIR build/cmake
    DEFINES ZSTD_BUILD_SHARED=OFF ZSTD_BUILD_PROGRAMS=OFF ZSTD_BUILD_TESTS=OFF
)

xer_android_cmake_dep(lz4
    GIT https://github.com/lz4/lz4.git
    TAG v1.10.0
    SOURCE_SUBDIR build/cmake
    DEFINES LZ4_BUILD_CLI=OFF LZ4_BUILD_LEGACY_LZ4C=OFF BUILD_SHARED_LIBS=OFF
)

xer_android_cmake_dep(libuv
    GIT https://github.com/libuv/libuv.git
    TAG v1.51.0
    DEFINES LIBUV_BUILD_TESTS=OFF LIBUV_BUILD_BENCH=OFF BUILD_TESTING=OFF
)

xer_android_cmake_dep(brotli
    GIT https://github.com/google/brotli.git
    TAG v1.1.0
    DEFINES BROTLI_DISABLE_TESTS=ON BROTLI_SHARED_LIBS=OFF
)

xer_android_cmake_dep(xz
    GIT https://github.com/tukaani-project/xz.git
    TAG v5.8.1
    DEFINES BUILD_SHARED_LIBS=OFF XZ_TOOL_XZ=OFF XZ_TOOL_XZDEC=OFF
            XZ_TOOL_LZMADEC=OFF XZ_TOOL_LZMAINFO=OFF XZ_TEST=OFF
)

xer_android_cmake_dep(bzip2
    GIT https://github.com/libarchive/bzip2.git
    TAG bzip2-1.0.8
    PATCH "${CMAKE_COMMAND}" -E copy
          "${CMAKE_CURRENT_LIST_DIR}/overlays/bzip2/CMakeLists.txt"
          "<SOURCE_DIR>/CMakeLists.txt"
)

xer_android_cmake_dep(expat
    GIT https://github.com/libexpat/libexpat.git
    TAG R_2_7_1
    SOURCE_SUBDIR expat
    DEFINES EXPAT_BUILD_TESTS=OFF EXPAT_BUILD_EXAMPLES=OFF
            EXPAT_BUILD_TOOLS=OFF EXPAT_SHARED_LIBS=OFF
)

xer_android_cmake_dep(libxml2
    GIT https://github.com/GNOME/libxml2.git
    TAG v2.13.8
    DEFINES LIBXML2_WITH_TESTS=OFF LIBXML2_WITH_PROGRAMS=OFF
            LIBXML2_WITH_PYTHON=OFF LIBXML2_WITH_LZMA=ON
            LIBXML2_WITH_ZLIB=ON LIBXML2_WITH_ICONV=OFF
            "ZLIB_ROOT=${XER_NATIVE_PREFIX}"
)
ExternalProject_Add_StepDependencies(libxml2 configure zlib xz)

xer_android_cmake_dep(libwebp
    GIT https://github.com/webmproject/libwebp.git
    TAG v1.6.0
    DEFINES WEBP_BUILD_ANIM_UTILS=OFF WEBP_BUILD_CWEBP=OFF WEBP_BUILD_DWEBP=OFF
            WEBP_BUILD_GIF2WEBP=OFF WEBP_BUILD_IMG2WEBP=OFF WEBP_BUILD_VWEBP=OFF
            WEBP_BUILD_WEBPINFO=OFF WEBP_BUILD_WEBPMUX=OFF WEBP_BUILD_EXTRAS=OFF
            WEBP_BUILD_LIBWEBPMUX=ON
)
ExternalProject_Add_StepDependencies(libwebp configure libpng libjpeg-turbo)

xer_android_cmake_dep(libtiff
    GIT https://gitlab.com/libtiff/libtiff.git
    TAG v4.7.0
    DEFINES tiff-tests=OFF tiff-tools=OFF tiff-contrib=OFF BUILD_SHARED_LIBS=OFF
            CMAKE_POLICY_VERSION_MINIMUM=3.5 lzma-static=ON
            "ZLIB_ROOT=${XER_NATIVE_PREFIX}"
)
ExternalProject_Add_StepDependencies(libtiff configure zlib libjpeg-turbo zstd xz)

xer_android_cmake_dep(imath
    GIT https://github.com/AcademySoftwareFoundation/Imath.git
    TAG v3.1.12
    DEFINES BUILD_TESTING=OFF BUILD_SHARED_LIBS=OFF
)

xer_android_cmake_dep(openexr
    GIT https://github.com/AcademySoftwareFoundation/openexr.git
    TAG v3.3.3
    PATCH "${CMAKE_COMMAND}" "-DSRC=<SOURCE_DIR>" -P "${CMAKE_CURRENT_LIST_DIR}/cmake/PatchOpenExrAndroid.cmake"
    DEFINES BUILD_TESTING=OFF OPENEXR_BUILD_TOOLS=OFF OPENEXR_BUILD_EXAMPLES=OFF
            BUILD_SHARED_LIBS=OFF OPENEXR_BUILD_PYTHON=OFF OPENEXR_INSTALL_DOCS=OFF
            BUILD_WEBSITE=OFF OPENEXR_FORCE_INTERNAL_IMATH=OFF
            "CMAKE_PREFIX_PATH=${XER_NATIVE_PREFIX}"
)
ExternalProject_Add_StepDependencies(openexr configure imath libdeflate)

xer_android_cmake_dep(freetype
    GIT https://github.com/freetype/freetype.git
    TAG VER-2-13-3
    DEFINES FT_DISABLE_ZLIB=FALSE FT_REQUIRE_ZLIB=ON FT_REQUIRE_PNG=ON
            FT_REQUIRE_BZIP2=ON FT_DISABLE_HARFBUZZ=TRUE FT_REQUIRE_BROTLI=ON
            "BROTLI_ROOT=${XER_NATIVE_PREFIX}" "ZLIB_ROOT=${XER_NATIVE_PREFIX}"
            "PNG_ROOT=${XER_NATIVE_PREFIX}"
)
ExternalProject_Add_StepDependencies(freetype configure zlib libpng brotli bzip2)

xer_android_cmake_dep(harfbuzz
    GIT https://github.com/harfbuzz/harfbuzz.git
    TAG 10.1.0
    DEFINES HB_BUILD_TESTS=OFF HB_BUILD_UTILS=OFF HB_BUILD_SUBSET=ON
            HB_HAVE_FREETYPE=ON HB_HAVE_GLIB=OFF HB_BUILD_SHARED_LIBS=OFF
            "CMAKE_PREFIX_PATH=${XER_NATIVE_PREFIX}"
)
ExternalProject_Add_StepDependencies(harfbuzz configure freetype)

# Application-facing utility libraries from the desktop dependency matrix.
xer_android_cmake_dep(yaml-cpp
    GIT https://github.com/jbeder/yaml-cpp.git
    TAG 0.8.0
    DEFINES YAML_CPP_BUILD_TESTS=OFF YAML_CPP_BUILD_TOOLS=OFF
            YAML_CPP_BUILD_CONTRIB=OFF YAML_BUILD_SHARED_LIBS=OFF
            YAML_CPP_INSTALL=ON CMAKE_POLICY_VERSION_MINIMUM=3.5
)

xer_android_cmake_dep(sqlite3
    URL https://www.sqlite.org/2024/sqlite-amalgamation-3460100.zip
    PATCH "${CMAKE_COMMAND}" -E copy
          "${CMAKE_CURRENT_LIST_DIR}/overlays/sqlite3/CMakeLists.txt"
          "<SOURCE_DIR>/CMakeLists.txt"
)

xer_android_cmake_dep(pugixml
    GIT https://github.com/zeux/pugixml.git
    TAG v1.15
)

xer_android_cmake_dep(libarchive
    GIT https://github.com/libarchive/libarchive.git
    TAG v3.8.1
    DEFINES ENABLE_TEST=OFF ENABLE_CPIO=OFF ENABLE_CAT=OFF ENABLE_TAR=OFF
            ENABLE_WERROR=OFF ENABLE_OPENSSL=OFF ENABLE_MBEDTLS=OFF ENABLE_NETTLE=OFF
            ENABLE_ICONV=OFF ENABLE_ACL=OFF ENABLE_XATTR=OFF ENABLE_ZLIB=ON
            ENABLE_BZip2=ON ENABLE_LZ4=ON ENABLE_LZMA=ON ENABLE_ZSTD=ON
            ENABLE_LIBXML2=ON ENABLE_EXPAT=ON CMAKE_INSTALL_LIBDIR=lib
            "CMAKE_PREFIX_PATH=${XER_NATIVE_PREFIX}"
)
ExternalProject_Add_StepDependencies(libarchive configure zlib bzip2 lz4 xz zstd libxml2 expat)

xer_android_cmake_dep(cereal
    GIT https://github.com/USCiLab/cereal.git
    TAG v1.3.2
    DEFINES JUST_INSTALL_CEREAL=ON CMAKE_POLICY_VERSION_MINIMUM=3.5
)

xer_android_cmake_dep(eigen3
    GIT https://gitlab.com/libeigen/eigen.git
    TAG 3.4.0
    DEFINES CMAKE_POLICY_VERSION_MINIMUM=3.5 BUILD_TESTING=OFF
)

xer_android_cmake_dep(mimalloc
    GIT https://github.com/microsoft/mimalloc.git
    TAG v2.2.4
    DEFINES MI_BUILD_SHARED=OFF MI_BUILD_OBJECT=OFF MI_BUILD_TESTS=OFF
            MI_OVERRIDE=OFF MI_PADDING=OFF
)

xer_android_cmake_dep(fxdiv
    GIT https://github.com/Maratyszcza/FXdiv.git
    TAG master
    PATCH "${CMAKE_COMMAND}" -E copy
          "${XER_REPO}/cmake/deps/fxdiv/CMakeLists.txt"
          "<SOURCE_DIR>/CMakeLists.txt"
)

xer_android_cmake_dep(fp16
    GIT https://github.com/Maratyszcza/FP16.git
    TAG master
    PATCH "${CMAKE_COMMAND}" -E copy
          "${XER_REPO}/cmake/deps/fp16/CMakeLists.txt"
          "<SOURCE_DIR>/CMakeLists.txt"
)

xer_android_cmake_dep(pthreadpool
    GIT https://github.com/google/pthreadpool.git
    TAG 39958dbee7f992bcf37ced23b3adaeeb162a7d54
    PATCH "${CMAKE_COMMAND}" -E copy
          "${CMAKE_CURRENT_LIST_DIR}/overlays/pthreadpool/CMakeLists.txt"
          "<SOURCE_DIR>/CMakeLists.txt"
)
ExternalProject_Add_StepDependencies(pthreadpool configure fxdiv)

# TLS plus curl are CPU-portable and contain no CUDA/Desktop-only code.
ExternalProject_Add(openssl
    URL https://github.com/openssl/openssl/releases/download/openssl-3.5.1/openssl-3.5.1.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    PREFIX "${CMAKE_BINARY_DIR}/ep/openssl"
    INSTALL_DIR "${XER_NATIVE_PREFIX}"
    CONFIGURE_COMMAND "${CMAKE_COMMAND}"
        "-DSOURCE_DIR=<SOURCE_DIR>"
        "-DBINARY_DIR=<BINARY_DIR>"
        "-DPREFIX=${XER_NATIVE_PREFIX}"
        "-DNDK=${XER_ANDROID_NDK}"
        "-DABI=${XER_ANDROID_ABI}"
        "-DAPI=${XER_ANDROID_API}"
        -P "${CMAKE_CURRENT_LIST_DIR}/cmake/ConfigureOpenSslAndroid.cmake"
    BUILD_COMMAND "${CMAKE_COMMAND}" -E env "PATH=${XER_ANDROID_LLVM_BIN}:$ENV{PATH}"
        "${XER_MAKE_PROGRAM}" -j${XER_NATIVE_JOBS}
    INSTALL_COMMAND "${CMAKE_COMMAND}" -E env "PATH=${XER_ANDROID_LLVM_BIN}:$ENV{PATH}"
        "${XER_MAKE_PROGRAM}" install_sw
    LOG_CONFIGURE TRUE LOG_BUILD TRUE LOG_INSTALL TRUE
)

xer_android_cmake_dep(curl
    GIT https://github.com/curl/curl.git
    TAG curl-8_11_1
    DEFINES BUILD_CURL_EXE=OFF CURL_USE_OPENSSL=ON CURL_USE_LIBPSL=OFF
            CURL_DISABLE_LDAP=ON CURL_DISABLE_LDAPS=ON USE_NGHTTP2=OFF
            CURL_USE_LIBSSH2=OFF BUILD_SHARED_LIBS=OFF
            "OPENSSL_ROOT_DIR=${XER_NATIVE_PREFIX}"
            "CMAKE_PREFIX_PATH=${XER_NATIVE_PREFIX}"
)
ExternalProject_Add_StepDependencies(curl configure openssl zlib brotli zstd)
