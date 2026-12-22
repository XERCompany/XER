cmake_minimum_required(VERSION 3.21)
project(xer-onnxruntime NONE)

# Opt-in, independent of the editor toolchain. Exactly one ORT distribution
# supplies the ABI, headers and provider libraries for a particular prefix.
include(ExternalProject)
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()
get_filename_component(repo "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)
set(XER_DEPS_PREFIX "${repo}/third_party/prefix" CACHE PATH "XER dependency prefix")
set(XER_ORT_VARIANT "cpu" CACHE STRING "ONNX Runtime distribution")
set_property(CACHE XER_ORT_VARIANT PROPERTY STRINGS cpu cuda directml)
if(NOT XER_ORT_VARIANT MATCHES "^(cpu|cuda|directml)$")
    message(FATAL_ERROR "Choose cpu, cuda or directml")
endif()
if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64|X86_64)$")
    message(FATAL_ERROR "These ONNX Runtime packages require x64")
endif()

set(variant "${XER_ORT_VARIANT}")
set(root "${XER_DEPS_PREFIX}/opt/onnxruntime-${variant}")
set(config_dir "${XER_DEPS_PREFIX}/lib/cmake/onnxruntime")
set(version "1.23.2")
set(base "https://github.com/microsoft/onnxruntime/releases/download/v${version}")
set(suffix "")
if(variant STREQUAL "cuda")
    set(suffix "-gpu")
endif()

if(variant STREQUAL "directml")
    if(NOT WIN32)
        message(FATAL_ERROR "DirectML requires Windows")
    endif()
    set(version "1.23.0")
    set(nuget "https://api.nuget.org/v3-flatcontainer")
    set(url "${nuget}/microsoft.ml.onnxruntime.directml/${version}/microsoft.ml.onnxruntime.directml.${version}.nupkg")
    set(hash a33ec2382b3c440bab74042a135733bb6e5085f293b908d3997688a58fe307e7)
    set(download_name DOWNLOAD_NAME onnxruntime.zip)
    set(inc build/native/include)
    set(lib runtimes/win-x64/native)
    ExternalProject_Add(directml
        URL "${nuget}/microsoft.ai.directml/1.15.4/microsoft.ai.directml.1.15.4.nupkg"
        URL_HASH SHA256=4e7cb7ddce8cf837a7a75dc029209b520ca0101470fcdf275c1f49736a3615b9
        DOWNLOAD_NAME directml.zip
        CONFIGURE_COMMAND "" BUILD_COMMAND ""
        INSTALL_COMMAND "${CMAKE_COMMAND}" -E copy_directory <SOURCE_DIR>/include "${root}/include"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${root}/lib"
        COMMAND "${CMAKE_COMMAND}" -E copy <SOURCE_DIR>/bin/x64-win/DirectML.dll "${root}/lib/"
        COMMAND "${CMAKE_COMMAND}" -E copy <SOURCE_DIR>/LICENSE.txt "${root}/DirectML-LICENSE.txt"
        COMMAND "${CMAKE_COMMAND}" -E copy <SOURCE_DIR>/LICENSE-CODE.txt "${root}/DirectML-LICENSE-CODE.txt")
elseif(WIN32)
    set(url "${base}/onnxruntime-win-x64${suffix}-${version}.zip")
    set(hash 0b38df9af21834e41e73d602d90db5cb06dbd1ca618948b8f1d66d607ac9f3cd)
    if(suffix)
        set(hash e77afdbbc2b8cb6da4e5a50d89841b48c44f3e47dce4fb87b15a2743786d0bb9)
    endif()
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(url "${base}/onnxruntime-linux-x64${suffix}-${version}.tgz")
    set(hash 1fa4dcaef22f6f7d5cd81b28c2800414350c10116f5fdd46a2160082551c5f9b)
    if(suffix)
        set(hash 2083e361072a79ce16a90dcd5f5cb3ab92574a82a3ce0ac01e5cfa3158176f53)
    endif()
else()
    message(FATAL_ERROR "Use a platform-specific ONNX Runtime package on this system")
endif()

if(NOT inc)
    set(inc include)
    set(lib lib)
endif()
configure_file(onnxruntimeConfig.cmake.in onnxruntimeConfig.cmake @ONLY)
ExternalProject_Add(ort-${variant}
    URL "${url}" URL_HASH SHA256=${hash} ${download_name}
    CONFIGURE_COMMAND "" BUILD_COMMAND ""
    INSTALL_COMMAND "${CMAKE_COMMAND}" -E copy_directory <SOURCE_DIR>/${inc} "${root}/include"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory <SOURCE_DIR>/${lib} "${root}/lib"
    COMMAND "${CMAKE_COMMAND}" -E copy <SOURCE_DIR>/LICENSE <SOURCE_DIR>/ThirdPartyNotices.txt "${root}/")
if(TARGET directml)
    add_dependencies(ort-${variant} directml)
endif()
# Updating the selection must also work when returning to an installed variant.
add_custom_target(onnxruntime ALL
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${config_dir}"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${CMAKE_BINARY_DIR}/onnxruntimeConfig.cmake" "${config_dir}/"
    DEPENDS ort-${variant})
