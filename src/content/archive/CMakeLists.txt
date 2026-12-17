# XER Archive Subsystem CMake Configuration
#
# Universal archive manager backed by libarchive (vcpkg). Kept as its own
# library so libarchive stays an optional dependency: when the port is not
# installed, src/content/CMakeLists.txt excludes this directory from the
# XER_Content glob and ArchiveManager is not built.

find_package(LibArchive REQUIRED)

# Static libarchive.a carries no transitive dep info: declare the
# archives it may have been built against so every .exe that links it
# stays fully static. Which of these exist depends on the deps-prefix
# build configuration of libarchive (there is no libb2/blake2 in the
# manifest, so b2 is intentionally absent) — link each one only when
# found. xmllite is a Windows import lib (CreateXml* for XAR TOC
# support).
if(MINGW)
    foreach(_dep lz4 zstd bz2 lzma z xml2 expat)
        find_library(_ARCHIVE_DEP_${_dep} NAMES lib${_dep}.a)
        if(_ARCHIVE_DEP_${_dep})
            target_link_libraries(LibArchive::LibArchive
                INTERFACE "${_ARCHIVE_DEP_${_dep}}")
        endif()
    endforeach()
    target_link_libraries(LibArchive::LibArchive INTERFACE xmllite)
elseif(MSVC)
    # Static archives carry no transitive dep info under MSVC either.
    # Names differ from the mingw prefix (zstd_static/zlibstatic/libxml2).
    foreach(_dep lz4 zstd z zlib bz2 lzma xml2 libxml2 expat)
        find_library(_ARCHIVE_DEP_${_dep} NAMES
            ${_dep}_static lib${_dep} ${_dep}
            zlibstatic zlib
            PATHS "${XER_DEPS_PREFIX}/lib" NO_DEFAULT_PATH)
        if(_ARCHIVE_DEP_${_dep})
            target_link_libraries(LibArchive::LibArchive
                INTERFACE "${_ARCHIVE_DEP_${_dep}}")
        endif()
    endforeach()
    # xmllite: CreateXmlReader for XAR TOC support; bcrypt: CNG Zip
    # encryption helpers. Both are Windows system import libraries.
    target_link_libraries(LibArchive::LibArchive INTERFACE xmllite bcrypt)
endif()

add_library(XER_Archive STATIC
    archive_manager.cc
    archive_manager.h
)

target_include_directories(XER_Archive
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/../..
)

target_link_libraries(XER_Archive
    PUBLIC
        LibArchive::LibArchive
)

target_compile_features(XER_Archive PUBLIC cxx_std_23)

if(MSVC)
    target_compile_options(XER_Archive PRIVATE /W4 /WX- /O2)
else()
    target_compile_options(XER_Archive PRIVATE -Wall -Wextra -Wpedantic -O3)
endif()
