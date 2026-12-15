# Compatibility package provider for the XER CMake target names inherited
# from the old vcpkg-oriented build. The artifacts themselves come only from
# XER_XERSYNC_PREFIX; this file contains no system-package fallback.

include_guard(GLOBAL)

function(xer_import_library target)
    set(options HEADER_ONLY)
    set(one_value_args)
    set(multi_value_args NAMES HEADERS LINK_LIBRARIES DEFINES)
    cmake_parse_arguments(XI "${options}" "${one_value_args}" "${multi_value_args}" ${ARGN})

    if(TARGET ${target})
        return()
    endif()

    set(_include_dir "${XER_XERSYNC_PREFIX}/include")
    if(XI_HEADERS)
        # find_path/find_library cache their result variable — clear it or
        # every later package would reuse the first hit.
        unset(_xer_compat_include CACHE)
        unset(_xer_compat_include)
        find_path(_xer_compat_include
            NAMES ${XI_HEADERS}
            PATHS "${XER_XERSYNC_PREFIX}/include"
            NO_DEFAULT_PATH)
        if(NOT _xer_compat_include)
            return()
        endif()
        set(_include_dir "${_xer_compat_include}")
    endif()

    if(XI_HEADER_ONLY)
        if(NOT IS_DIRECTORY "${_include_dir}")
            return()
        endif()
        add_library(${target} INTERFACE IMPORTED GLOBAL)
        set_target_properties(${target} PROPERTIES
            INTERFACE_INCLUDE_DIRECTORIES "${_include_dir}")
    else()
        unset(_xer_compat_library CACHE)
        unset(_xer_compat_library)
        find_library(_xer_compat_library
            NAMES ${XI_NAMES}
            PATHS "${XER_XERSYNC_PREFIX}/lib"
            NO_DEFAULT_PATH)
        if(NOT _xer_compat_library)
            return()
        endif()
        add_library(${target} UNKNOWN IMPORTED GLOBAL)
        set_target_properties(${target} PROPERTIES
            IMPORTED_LOCATION "${_xer_compat_library}"
            INTERFACE_INCLUDE_DIRECTORIES "${_include_dir}")
    endif()

    if(XI_LINK_LIBRARIES)
        set_property(TARGET ${target} APPEND PROPERTY
            INTERFACE_LINK_LIBRARIES "${XI_LINK_LIBRARIES}")
    endif()
    if(XI_DEFINES)
        set_property(TARGET ${target} APPEND PROPERTY
            INTERFACE_COMPILE_DEFINITIONS "${XI_DEFINES}")
    endif()
endfunction()

function(xer_interface_alias alias target)
    if(TARGET ${alias} OR NOT TARGET ${target})
        return()
    endif()
    add_library(${alias} INTERFACE IMPORTED GLOBAL)
    set_target_properties(${alias} PROPERTIES
        INTERFACE_LINK_LIBRARIES "${target}")
endfunction()

function(xer_resolve_compat_package package_name)
    if(package_name STREQUAL "unofficial-fxdiv")
        xer_import_library(unofficial::fxdiv::fxdiv
            HEADER_ONLY
            HEADERS fxdiv.h
            DEFINES FXDIV_USE_INLINE_ASSEMBLY=0)

    elseif(package_name STREQUAL "unofficial-fp16")
        xer_import_library(unofficial::fp16::fp16
            HEADER_ONLY
            HEADERS fp16.h)

    elseif(package_name STREQUAL "unofficial-pthreadpool")
        if(CMAKE_C_COMPILER_LOADED OR CMAKE_CXX_COMPILER_LOADED)
            _find_package(Threads QUIET)
        endif()
        xer_import_library(unofficial::fxdiv::fxdiv
            HEADER_ONLY
            HEADERS fxdiv.h
            DEFINES FXDIV_USE_INLINE_ASSEMBLY=0)
        set(_pp_links "")
        if(TARGET Threads::Threads)
            list(APPEND _pp_links Threads::Threads)
        endif()
        if(TARGET unofficial::fxdiv::fxdiv)
            list(APPEND _pp_links unofficial::fxdiv::fxdiv)
        endif()
        xer_import_library(unofficial::pthreadpool
            NAMES pthreadpool XER-pthreadpool
            HEADERS pthreadpool.h
            LINK_LIBRARIES ${_pp_links})

    elseif(package_name STREQUAL "unofficial-sqlite3")
        xer_import_library(unofficial::sqlite3::sqlite3
            NAMES sqlite3 XER-sqlite3
            HEADERS sqlite3.h)

    elseif(package_name STREQUAL "unofficial-brotli")
        xer_import_library(unofficial::brotli::brotlicommon
            NAMES brotlicommon brotlicommon-static)
        xer_import_library(unofficial::brotli::brotlidec
            NAMES brotlidec brotlidec-static
            LINK_LIBRARIES unofficial::brotli::brotlicommon)
        xer_import_library(unofficial::brotli::brotlienc
            NAMES brotlienc brotlienc-static
            LINK_LIBRARIES unofficial::brotli::brotlicommon)

    elseif(package_name STREQUAL "unofficial-xnnpack")
        set(_xnn_links "")
        if(TARGET unofficial::pthreadpool)
            list(APPEND _xnn_links unofficial::pthreadpool)
        endif()
        xer_import_library(unofficial::xnnpack::XNNPACK
            NAMES xnnpack XER-xnnpack
            HEADERS xnnpack.h
            LINK_LIBRARIES ${_xnn_links})

    elseif(package_name STREQUAL "unofficial-libffi")
        xer_import_library(unofficial::libffi::libffi
            NAMES ffi libffi XER-libffi
            HEADERS ffi.h)

    elseif(package_name STREQUAL "unofficial-shaderc")
        xer_import_library(unofficial::shaderc::shaderc
            NAMES shaderc shaderc_combined libshaderc XER-shaderc
            HEADERS shaderc/shaderc.h)
        xer_import_library(unofficial::shaderc::shaderc_util
            NAMES shaderc_util libshaderc_util)

    elseif(package_name STREQUAL "unofficial-skia")
        xer_import_library(unofficial::skia::skia
            NAMES skia libskia
            HEADERS core/SkCanvas.h)
        # skia's Windows font manager calls Uniscribe (ScriptItemize/
        # ScriptShape/ScriptFreeCache) — system import lib, must ride the
        # interface since the static archive carries no transitive info.
        if(WIN32 AND TARGET unofficial::skia::skia)
            # usp10: uniscribe text shaping. d3dcompiler/d3d11/d3d12/dxgi:
            # the ganesh D3D backend compiled into the GPU-enabled skia
            # archive — the xwin sdk ships all four import libs.
            target_link_libraries(unofficial::skia::skia INTERFACE
                usp10 d3dcompiler d3d11 d3d12 dxgi)
        endif()

    elseif(package_name STREQUAL "unofficial-libmupdf")
        xer_import_library(unofficial::libmupdf::libmupdf
            NAMES mupdf libmupdf XER-libmupdf
            HEADERS mupdf/fitz.h)

    elseif(package_name STREQUAL "unofficial-tinyexr")
        xer_import_library(unofficial::tinyexr::tinyexr
            HEADER_ONLY
            HEADERS tinyexr.h)

    elseif(package_name STREQUAL "ICU")
        # The xersync ICU build merges all modules into one archive
        # (libXER-icu.a); every requested component maps onto it.
        unset(_xer_compat_icu CACHE)
        unset(_xer_compat_icu)
        find_library(_xer_compat_icu
            NAMES XER-icu icuuc libicuuc
            PATHS "${XER_XERSYNC_PREFIX}/lib"
            NO_DEFAULT_PATH)
        if(_xer_compat_icu)
            foreach(_comp uc i18n io data)
                if(NOT TARGET ICU::${_comp})
                    add_library(ICU::${_comp} UNKNOWN IMPORTED GLOBAL)
                    set_target_properties(ICU::${_comp} PROPERTIES
                        IMPORTED_LOCATION "${_xer_compat_icu}"
                        INTERFACE_INCLUDE_DIRECTORIES "${XER_XERSYNC_PREFIX}/include"
                        INTERFACE_COMPILE_DEFINITIONS "U_STATIC_IMPLEMENTATION")
                endif()
            endforeach()
            set(ICU_INCLUDE_DIR "${XER_XERSYNC_PREFIX}/include"
                CACHE PATH "xersync icu")
            set(ICU_LIBRARY "${_xer_compat_icu}" CACHE FILEPATH "xersync icu")
        endif()

    elseif(package_name STREQUAL "Boost")
        # boost is header-only in the xersync prefix (header_copy
        # install); Boost::boost is the interface target consumers use.
        if(EXISTS "${XER_XERSYNC_PREFIX}/include/boost/version.hpp" AND
           NOT TARGET Boost::boost)
            add_library(Boost::boost INTERFACE IMPORTED GLOBAL)
            set_target_properties(Boost::boost PROPERTIES
                INTERFACE_INCLUDE_DIRECTORIES "${XER_XERSYNC_PREFIX}/include")
        endif()

    elseif(package_name STREQUAL "FFTW3f")
        xer_import_library(FFTW3::fftw3f
            NAMES fftw3f fftw3f-3 libfftw3f libfftw3f-3 XER-fftw3
            HEADERS fftw3.h)
    endif()

    if(package_name STREQUAL "unofficial-brotli")
        if(TARGET unofficial::brotli::brotlicommon AND
           TARGET unofficial::brotli::brotlidec AND
           TARGET unofficial::brotli::brotlienc)
            set(XER_COMPAT_PACKAGE_FOUND TRUE PARENT_SCOPE)
        else()
            set(XER_COMPAT_PACKAGE_FOUND FALSE PARENT_SCOPE)
        endif()
    elseif(package_name STREQUAL "unofficial-shaderc")
        if(TARGET unofficial::shaderc::shaderc)
            set(XER_COMPAT_PACKAGE_FOUND TRUE PARENT_SCOPE)
        else()
            set(XER_COMPAT_PACKAGE_FOUND FALSE PARENT_SCOPE)
        endif()
    else()
        set(_compat_target "")
        if(package_name STREQUAL "unofficial-fxdiv")
            set(_compat_target unofficial::fxdiv::fxdiv)
        elseif(package_name STREQUAL "unofficial-fp16")
            set(_compat_target unofficial::fp16::fp16)
        elseif(package_name STREQUAL "unofficial-pthreadpool")
            set(_compat_target unofficial::pthreadpool)
        elseif(package_name STREQUAL "unofficial-sqlite3")
            set(_compat_target unofficial::sqlite3::sqlite3)
        elseif(package_name STREQUAL "unofficial-xnnpack")
            set(_compat_target unofficial::xnnpack::XNNPACK)
        elseif(package_name STREQUAL "unofficial-libffi")
            set(_compat_target unofficial::libffi::libffi)
        elseif(package_name STREQUAL "unofficial-skia")
            set(_compat_target unofficial::skia::skia)
        elseif(package_name STREQUAL "unofficial-libmupdf")
            set(_compat_target unofficial::libmupdf::libmupdf)
        elseif(package_name STREQUAL "unofficial-tinyexr")
            set(_compat_target unofficial::tinyexr::tinyexr)
        elseif(package_name STREQUAL "FFTW3f")
            set(_compat_target FFTW3::fftw3f)
        elseif(package_name STREQUAL "ICU")
            set(_compat_target ICU::uc)
        elseif(package_name STREQUAL "Boost")
            set(_compat_target Boost::boost)
        endif()
        if(_compat_target AND TARGET ${_compat_target})
            set(XER_COMPAT_PACKAGE_FOUND TRUE PARENT_SCOPE)
        else()
            set(XER_COMPAT_PACKAGE_FOUND FALSE PARENT_SCOPE)
        endif()
    endif()
endfunction()

function(xer_apply_dependency_aliases)
    # Canonicalize common upstream export names to the target names already
    # used by the project. These are aliases only; no library probing happens
    # outside XER_XERSYNC_PREFIX.
    if(TARGET zstd::libzstd_static)
        xer_interface_alias(zstd::libzstd zstd::libzstd_static)
    elseif(TARGET zstd::libzstd_shared)
        xer_interface_alias(zstd::libzstd zstd::libzstd_shared)
    endif()

    if(TARGET flatbuffers::flatbuffers)
        # already canonical
    elseif(TARGET flatbuffers)
        xer_interface_alias(flatbuffers::flatbuffers flatbuffers)
    endif()

    foreach(_oblas IN ITEMS openblas::openblas OpenBLAS::blaser openblas)
        if(TARGET ${_oblas})
            xer_interface_alias(OpenBLAS::OpenBLAS ${_oblas})
            break()
        endif()
    endforeach()

    foreach(_spt IN ITEMS SPIRV-Tools::SPIRV-Tools SPIRV-Tools::spirv-tools SPIRV-Tools::SPIRV-Tools-shared)
        if(TARGET ${_spt})
            xer_interface_alias(SPIRV-Tools-shared ${_spt})
            break()
        endif()
    endforeach()

    if(TARGET mimalloc-static)
        xer_interface_alias(mimalloc mimalloc-static)
    endif()
    if(TARGET folly)
        xer_interface_alias(Folly::folly folly)
    endif()
endfunction()

set(XER_COMPAT_PACKAGES
    unofficial-fxdiv
    unofficial-fp16
    unofficial-pthreadpool
    unofficial-sqlite3
    unofficial-brotli
    unofficial-xnnpack
    unofficial-libffi
    unofficial-shaderc
    unofficial-skia
    unofficial-libmupdf
    unofficial-tinyexr
    ICU
    Boost
    FFTW3f)

# find_package is wrapped once, centrally. Native upstream package configs in
# the XERSyncDev prefix are used unchanged; only vcpkg-compatible package names
# without native configs are synthesized from prefix artifacts.
macro(find_package)
    set(_xer_fp_name "${ARGV0}")
    set(_xer_fp_required FALSE)
    foreach(_xer_fp_arg ${ARGV})
        if(_xer_fp_arg STREQUAL "REQUIRED")
            set(_xer_fp_required TRUE)
        endif()
    endforeach()

    if("${_xer_fp_name}" IN_LIST XER_COMPAT_PACKAGES)
        xer_resolve_compat_package("${_xer_fp_name}")
        set(${_xer_fp_name}_FOUND ${XER_COMPAT_PACKAGE_FOUND})
        if(NOT XER_COMPAT_PACKAGE_FOUND AND _xer_fp_required)
            message(FATAL_ERROR
                "Required package ${_xer_fp_name} is not available in "
                "XER_XERSYNC_PREFIX=${XER_XERSYNC_PREFIX}. Build it with "
                "xer_sync_dev --cmake-build-all.")
        endif()
    elseif(("${_xer_fp_name}" STREQUAL "Vulkan-Headers" OR
            "${_xer_fp_name}" STREQUAL "VulkanHeaders") AND
           TARGET Vulkan::Headers)
        # CMake's own FindVulkan already created Vulkan::Headers as an
        # interface target. Re-including the upstream export set would then
        # define Vulkan::HppModule while Vulkan::Headers exists, tripping
        # the export file's all-or-nothing consistency check. The headers
        # target is what consumers need; HppModule (C++20 modules) is unused.
        set(${_xer_fp_name}_FOUND TRUE)
    else()
        _find_package(${ARGV})
    endif()
    xer_apply_dependency_aliases()
endmacro()
