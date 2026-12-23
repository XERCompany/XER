cmake_minimum_required(VERSION 3.21)
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(xer-mve-deps NONE)
    include(ExternalProject)
    get_filename_component(repo "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)
    set(XER_PREFIX "${repo}/third_party/prefix" CACHE PATH "XER dependency prefix")
    # Standalone CI uses the same amalgamation and overlay as the superbuild.
    ExternalProject_Add(sqlite3
        URL https://www.sqlite.org/2024/sqlite-amalgamation-3460100.zip
        PATCH_COMMAND "${CMAKE_COMMAND}" -E copy
            "${repo}/cmake/deps/sqlite3/CMakeLists.txt" <SOURCE_DIR>/
        CMAKE_ARGS "-DCMAKE_INSTALL_PREFIX=${XER_PREFIX}" -DCMAKE_BUILD_TYPE=Release)
endif()

ExternalProject_Add(hnswlib
    URL https://codeload.github.com/nmslib/hnswlib/tar.gz/refs/tags/v0.8.0
    URL_HASH SHA256=cf61d7dd8dc9bfba7f4abe0ed26698e90ac9f49a0badb2e1b0f3ba89b72cf3bb
    DOWNLOAD_NAME hnswlib-0.8.0.tar.gz
    CONFIGURE_COMMAND "" BUILD_COMMAND ""
    INSTALL_COMMAND "${CMAKE_COMMAND}" -E copy_directory
        <SOURCE_DIR>/hnswlib "${XER_PREFIX}/include/hnswlib"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${XER_PREFIX}/share/hnswlib"
    COMMAND "${CMAKE_COMMAND}" -E copy <SOURCE_DIR>/LICENSE "${XER_PREFIX}/share/hnswlib/LICENSE")
