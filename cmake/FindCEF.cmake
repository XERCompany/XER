# FindCEF.cmake — locate the CEF binary distribution provisioned by
# InstallCef.ps1 into third_party/cef/cef_windows64.
#
# On success:
#   CEF::libcef              — imported libcef.dll + implib (delay-loaded)
#   CEF::libcef_dll_wrapper  — the wrapper static lib, built from the
#                              distribution's libcef_dll/ sources with the
#                              project toolchain (/MT static CRT)
#   CEF_ROOT, CEF_RELEASE_DIR, CEF_RESOURCES_DIR — deploy paths for the
#   *_cef_deploy custom targets (video_editor/ide_xejso).
#
# On absence: sets CEF_FOUND=FALSE and returns quietly — src/cef falls
# back to inert stubs.

if(NOT CEF_ROOT)
    get_filename_component(_xer_repo "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
    # Prefix-first: the cef EP in tools/build-deps installs the full distro
    # layout at <prefix>/opt/cef. The legacy manual provision under
    # third_party/cef remains as a fallback for trees predating the EP.
    if(IS_DIRECTORY "${_xer_repo}/third_party/prefix/opt/cef/cmake")
        set(CEF_ROOT "${_xer_repo}/third_party/prefix/opt/cef")
    else()
        set(CEF_ROOT "${_xer_repo}/third_party/cef/cef_windows64")
    endif()
endif()

if(NOT IS_DIRECTORY "${CEF_ROOT}/cmake")
    set(CEF_FOUND FALSE)
    return()
endif()

# The minimal windows64 distribution ships no cef_sandbox.lib and XER runs
# every process with settings.no_sandbox = true — the option must be forced
# off *before* the distro cmake evaluates it.
set(USE_SANDBOX OFF CACHE BOOL "CEF sandbox (no cef_sandbox.lib in minimal dist)" FORCE)

# Hand off to the distribution's own FindCEF.cmake — it pulls in
# cef_variables/cef_macros which define CEF_* flag lists and helpers.
# cef_variables.cmake zeroes CMAKE_CXX_FLAGS* under Ninja "to avoid
# warnings" — that wipes the toolchain's /winsysroot and /EHsc for every
# target defined afterwards, so snapshot and restore them.
set(_xer_cxx_flags         "${CMAKE_CXX_FLAGS}")
set(_xer_cxx_flags_debug   "${CMAKE_CXX_FLAGS_DEBUG}")
set(_xer_cxx_flags_release "${CMAKE_CXX_FLAGS_RELEASE}")
set(_xer_c_flags           "${CMAKE_C_FLAGS}")
set(_xer_c_flags_debug     "${CMAKE_C_FLAGS_DEBUG}")
set(_xer_c_flags_release   "${CMAKE_C_FLAGS_RELEASE}")

include("${CEF_ROOT}/cmake/FindCEF.cmake")

set(CMAKE_CXX_FLAGS         "${_xer_cxx_flags}")
set(CMAKE_CXX_FLAGS_DEBUG   "${_xer_cxx_flags_debug}")
set(CMAKE_CXX_FLAGS_RELEASE "${_xer_cxx_flags_release}")
set(CMAKE_C_FLAGS           "${_xer_c_flags}")
set(CMAKE_C_FLAGS_DEBUG     "${_xer_c_flags_debug}")
set(CMAKE_C_FLAGS_RELEASE   "${_xer_c_flags_release}")

# The distro enables /WX; clang-cl warns on constructs MSVC tolerates in
# the wrapper sources — warnings are not worth a hard failure here.
list(REMOVE_ITEM CEF_COMPILER_FLAGS /WX)

# libcef_dll_wrapper — built from source so it uses the project CRT (/MT).
if(NOT TARGET libcef_dll_wrapper)
    add_subdirectory("${CEF_LIBCEF_DLL_WRAPPER_PATH}"
                     "${CMAKE_BINARY_DIR}/cef_libcef_dll_wrapper")
endif()
if(NOT TARGET CEF::libcef_dll_wrapper)
    add_library(CEF::libcef_dll_wrapper ALIAS libcef_dll_wrapper)
endif()

# libcef.dll import library — delay-loaded so launch stays cheap until the
# first CefInitialize, and delayimp.lib covers the helper.
if(NOT TARGET CEF::libcef)
    add_library(CEF::libcef SHARED IMPORTED GLOBAL)
    set_target_properties(CEF::libcef PROPERTIES
        IMPORTED_LOCATION "${CEF_BINARY_DIR_RELEASE}/libcef.dll"
        IMPORTED_LOCATION_RELEASE "${CEF_BINARY_DIR_RELEASE}/libcef.dll"
        IMPORTED_IMPLIB "${CEF_LIB_RELEASE}"
        IMPORTED_IMPLIB_RELEASE "${CEF_LIB_RELEASE}"
        INTERFACE_INCLUDE_DIRECTORIES "${CEF_INCLUDE_PATH};${CEF_INCLUDE_PATH}/include"
        INTERFACE_LINK_OPTIONS "/DELAYLOAD:libcef.dll"
        INTERFACE_LINK_LIBRARIES delayimp.lib)
endif()

set(CEF_RELEASE_DIR   "${CEF_BINARY_DIR_RELEASE}")
set(CEF_RESOURCES_DIR "${CEF_RESOURCE_DIR}")
set(CEF_FOUND TRUE)
