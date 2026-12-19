# Graphics/font/UI-adjacent portable dependencies. No CUDA, Direct3D, or
# Windows-only compatibility layers are part of this Android build.

xer_android_meson_dep(fontconfig
    GIT https://gitlab.freedesktop.org/fontconfig/fontconfig.git
    TAG 2.15.0
    OPTIONS -Dtests=disabled -Ddoc=disabled -Dtools=disabled
)
ExternalProject_Add_StepDependencies(fontconfig configure freetype expat)

xer_android_meson_dep(pixman
    GIT https://gitlab.freedesktop.org/pixman/pixman.git
    TAG pixman-0.44.2
    OPTIONS -Dtests=disabled -Ddemos=disabled -Dgtk=disabled
            -Dcpu-features-path=${XER_ANDROID_NDK}/sources/android/cpufeatures
)

xer_android_meson_dep(cairo
    GIT https://gitlab.freedesktop.org/cairo/cairo.git
    TAG 1.18.2
    OPTIONS -Dtests=disabled -Dspectre=disabled -Dsymbol-lookup=disabled
            -Dgtk_doc=false -Dxlib=disabled -Dxcb=disabled -Dxlib-xcb=disabled
            -Dquartz=disabled -Ddwrite=disabled
    PATCH "${CMAKE_COMMAND}" "-DSRC=<SOURCE_DIR>"
          -P "${XER_REPO}/cmake/deps/CairoNoUtils.cmake"
)
ExternalProject_Add_StepDependencies(cairo configure zlib libpng freetype fontconfig pixman)

xer_android_cmake_dep(SDL2
    GIT https://github.com/libsdl-org/SDL.git
    TAG release-2.30.9
    DEFINES SDL_SHARED=OFF SDL_STATIC=ON SDL_TEST=OFF
)

xer_android_cmake_dep(vulkan-headers
    GIT https://github.com/KhronosGroup/Vulkan-Headers.git
    TAG v1.4.303
)

xer_android_cmake_dep(vulkan-utility-libraries
    GIT https://github.com/KhronosGroup/Vulkan-Utility-Libraries.git
    TAG v1.4.303
    DEFINES VUL_MOCK_ANDROID=OFF BUILD_TESTS=OFF
)
ExternalProject_Add_StepDependencies(vulkan-utility-libraries configure vulkan-headers)

xer_android_cmake_dep(spirv-headers
    GIT https://github.com/KhronosGroup/SPIRV-Headers.git
    TAG main
)

xer_android_cmake_dep(spirv-tools
    GIT https://github.com/KhronosGroup/SPIRV-Tools.git
    TAG main
    DEFINES SPIRV_SKIP_TESTS=ON SPIRV_WERROR=OFF BUILD_SHARED_LIBS=OFF
            "SPIRV-Headers_SOURCE_DIR=${CMAKE_BINARY_DIR}/ep/spirv-headers/src/spirv-headers"
            "CMAKE_PREFIX_PATH=${XER_NATIVE_PREFIX}"
)
ExternalProject_Add_StepDependencies(spirv-tools configure spirv-headers)

xer_android_cmake_dep(glslang
    GIT https://github.com/KhronosGroup/glslang.git
    TAG main
    DEFINES GLSLANG_TESTS=OFF GLSLANG_ENABLE_INSTALL=ON
            ALLOW_EXTERNAL_SPIRV_TOOLS=ON ENABLE_GLSLANG_BINARIES=OFF ENABLE_HLSL=ON
            "CMAKE_PREFIX_PATH=${XER_NATIVE_PREFIX}"
)
ExternalProject_Add_StepDependencies(glslang configure spirv-tools spirv-headers)

if(XER_ANDROID_ARCH MATCHES "^x86")
    set(XER_GGML_AVX2 ON)
else()
    set(XER_GGML_AVX2 OFF)
endif()

xer_android_cmake_dep(ggml
    GIT https://github.com/ggml-org/ggml.git
    TAG v0.9.4
    DEFINES GGML_BUILD_TESTS=OFF GGML_BUILD_EXAMPLES=OFF GGML_NATIVE=OFF
            GGML_BACKEND_DL=OFF GGML_OPENMP=OFF GGML_AVX2=${XER_GGML_AVX2}
            GGML_FMA=${XER_GGML_AVX2} GGML_F16C=${XER_GGML_AVX2}
            GGML_CUDA=OFF GGML_VULKAN=OFF
            "CMAKE_PREFIX_PATH=${XER_NATIVE_PREFIX}"
    PATCH "${CMAKE_COMMAND}" "-DSRC=<SOURCE_DIR>"
          -P "${XER_REPO}/cmake/deps/GgmlConstPatch.cmake"
)

# Skia pinned at the same commit as the desktop superbuild, built through the
# Android NDK backend of Skia's own GN toolchain. CUDA/Direct3D are not part of
# this target; the initial portable export is the CPU/software Skia archive.
if(XER_ANDROID_ARCH STREQUAL "arm64")
    set(XER_SKIA_TARGET_CPU arm64)
elseif(XER_ANDROID_ARCH STREQUAL "arm")
    set(XER_SKIA_TARGET_CPU arm)
elseif(XER_ANDROID_ARCH STREQUAL "x86_64")
    set(XER_SKIA_TARGET_CPU x64)
else()
    set(XER_SKIA_TARGET_CPU x86)
endif()

find_program(XER_GN_EXECUTABLE NAMES gn REQUIRED)
find_program(XER_NINJA_EXECUTABLE NAMES ninja REQUIRED)
set(_skia_work "${CMAKE_BINARY_DIR}/skia-work")
set(_skia_out "${_skia_work}/out-${XER_ANDROID_ABI}")

ExternalProject_Add(skia
    PREFIX "${CMAKE_BINARY_DIR}/ep/skia"
    INSTALL_DIR "${XER_NATIVE_PREFIX}"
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
    CONFIGURE_COMMAND "${CMAKE_COMMAND}"
        "-DSKIA_SRC=${_skia_work}/skia"
        "-DOUT=${_skia_out}"
        "-DGN=${XER_GN_EXECUTABLE}"
        "-DNDK=${XER_ANDROID_NDK}"
        "-DAPI=${XER_ANDROID_API}"
        "-DTARGET_CPU=${XER_SKIA_TARGET_CPU}"
        "-DPREFIX=${XER_NATIVE_PREFIX}"
        -P "${CMAKE_CURRENT_LIST_DIR}/cmake/EpSkiaAndroidGen.cmake"
    BUILD_COMMAND "${CMAKE_COMMAND}"
        "-DSKIA_SRC=${_skia_work}/skia"
        "-DOUT=${_skia_out}"
        "-DNINJA=${XER_NINJA_EXECUTABLE}"
        -P "${CMAKE_CURRENT_LIST_DIR}/cmake/EpSkiaAndroidBuild.cmake"
    INSTALL_COMMAND "${CMAKE_COMMAND}"
        "-DSKIA_SRC=${_skia_work}/skia"
        "-DOUT=${_skia_out}"
        "-DPREFIX=${XER_NATIVE_PREFIX}"
        -P "${CMAKE_CURRENT_LIST_DIR}/cmake/EpSkiaAndroidInstall.cmake"
    LOG_DOWNLOAD TRUE LOG_CONFIGURE TRUE LOG_BUILD TRUE LOG_INSTALL TRUE
    USES_TERMINAL_DOWNLOAD TRUE USES_TERMINAL_CONFIGURE TRUE USES_TERMINAL_BUILD TRUE
    BUILD_BYPRODUCTS "${_skia_out}/libskia.a"
)
ExternalProject_Add_StepDependencies(skia configure
    zlib libpng libjpeg-turbo libwebp expat freetype harfbuzz bzip2 brotli)
