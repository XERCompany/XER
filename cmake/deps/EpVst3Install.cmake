# EpVst3Install.cmake — PATCH_COMMAND for the vst3sdk EP.
#
# The Steinberg SDK ships no install() rules; append them so `cmake
# --install` produces the same layout the old vcpkg port used:
#   include/vst3sdk/{base,pluginterfaces,public.sdk}/**/*.h
#   lib/vst3sdk/{base,pluginterfaces,sdk,sdk_common,sdk_hosting}.lib
#
#   cmake -DSDK_DIR=<checkout> -P EpVst3Install.cmake

if(NOT SDK_DIR)
    message(FATAL_ERROR "EpVst3Install: SDK_DIR required")
endif()

set(_rules [=[

# appended by EpVst3Install.cmake (XER build-deps patch)
install(TARGETS base pluginterfaces sdk sdk_common sdk_hosting
        ARCHIVE DESTINATION lib/vst3sdk)
install(DIRECTORY base pluginterfaces public.sdk
        DESTINATION include/vst3sdk
        FILES_MATCHING PATTERN "*.h")
]=])

file(STRINGS "${SDK_DIR}/CMakeLists.txt" _cur)
if(NOT "DESTINATION lib/vst3sdk" IN_LIST _cur)
    file(APPEND "${SDK_DIR}/CMakeLists.txt" "${_rules}")
    message(STATUS "EpVst3Install: install rules appended")
else()
    message(STATUS "EpVst3Install: already patched")
endif()
