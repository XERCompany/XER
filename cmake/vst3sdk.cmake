# VST3 SDK integration.
#
# The SDK is built by tools/build-deps (ep_cmake(vst3sdk)) and installed
# into the shared prefix with the same layout the vcpkg port used:
#   include/vst3sdk/{base,pluginterfaces,public.sdk}/**/*.h
#   lib/vst3sdk/{base,pluginterfaces,sdk,sdk_common,sdk_hosting}.lib
#
# This file only wires the prefix copy into the XER_VST3SDK interface
# target consumed by src/audio.

set(_xer_vst3sdk_root "${XER_DEPS_PREFIX}")

if(NOT IS_DIRECTORY "${_xer_vst3sdk_root}/include/vst3sdk"
        OR NOT IS_DIRECTORY "${_xer_vst3sdk_root}/lib/vst3sdk")
    message(FATAL_ERROR
        "vst3sdk not found in XER_DEPS_PREFIX=${_xer_vst3sdk_root}. "
        "Build it with: cmake --build third_party/.build-deps --target vst3sdk")
endif()

add_library(XER_VST3SDK INTERFACE)
target_include_directories(XER_VST3SDK INTERFACE
    "${_xer_vst3sdk_root}/include/vst3sdk")

foreach(_xer_vst3sdk_lib IN ITEMS base pluginterfaces sdk sdk_common sdk_hosting)
    set(_xer_vst3sdk_path "${_xer_vst3sdk_root}/lib/vst3sdk/${_xer_vst3sdk_lib}.lib")
    if(NOT EXISTS "${_xer_vst3sdk_path}")
        set(_xer_vst3sdk_path "${_xer_vst3sdk_root}/lib/vst3sdk/lib${_xer_vst3sdk_lib}.a")
    endif()
    if(NOT EXISTS "${_xer_vst3sdk_path}")
        message(SEND_ERROR
            "vst3sdk: '${_xer_vst3sdk_lib}' not found in ${_xer_vst3sdk_root}/lib/vst3sdk")
    endif()
    target_link_libraries(XER_VST3SDK INTERFACE "${_xer_vst3sdk_path}")
endforeach()

message(STATUS "VST3 SDK: using deps-prefix copy (${_xer_vst3sdk_root})")
