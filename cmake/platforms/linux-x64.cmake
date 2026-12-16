# Toolchain file: Linux x86_64 (Ubuntu/Debian + GCC).
#
#   cmake --preset linux-release
#   # or: cmake -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/platforms/linux-x64.cmake ...
#
# Dependencies resolve via cmake/deps/deps_prefix.cmake (the tools/build-deps
# superbuild prefix). No vcpkg toolchain is used.

set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

set(CMAKE_C_COMPILER   gcc  CACHE FILEPATH "C compiler"   FORCE)
set(CMAKE_CXX_COMPILER g++  CACHE FILEPATH "C++ compiler" FORCE)

# pkg-config must find distro .pc files.
find_program(XER_PKG_CONFIG_EXECUTABLE NAMES pkg-config)
if(XER_PKG_CONFIG_EXECUTABLE)
    set(ENV{PKG_CONFIG_PATH} "/usr/lib/x86_64-linux-gnu/pkgconfig:/usr/share/pkgconfig:/usr/local/lib/pkgconfig:$ENV{PKG_CONFIG_PATH}")
endif()

# build-deps dependency tree: when third_party/prefix exists (produced by
# `cmake --build third_party/.build-deps`), prefer those upstream-built
# libraries over system packages — libraries for the project come
# exclusively through the deps prefix.
get_filename_component(XER_REPO_ROOT "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(XER_DEPS_PREFIX "${XER_REPO_ROOT}/third_party/prefix")
if(EXISTS "${XER_DEPS_PREFIX}")
    list(PREPEND CMAKE_PREFIX_PATH "${XER_DEPS_PREFIX}")
    set(XER_HAVE_DEPS_PREFIX ON CACHE BOOL "build-deps tree present" FORCE)
    message(STATUS "build-deps deps: ${XER_DEPS_PREFIX}")
endif()
