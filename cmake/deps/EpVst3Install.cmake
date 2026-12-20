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

# platform detection keys off the host because ep builds are native cmake
# invocations — on a linux build VM it picks module_linux even though the
# target is always windows. prefer the explicit system name. the upstream
# file is CRLF — match with explicit carriage returns.
set(_detect "${SDK_DIR}/cmake/modules/SMTG_DetectPlatform.cmake")
if(EXISTS "${_detect}")
    file(READ "${_detect}" _d)
    set(_crlf_old "if(APPLE)
        set(SMTG_MAC TRUE CACHE INTERNAL \${SMTG_PLATFORM_DETECTION_COMMENT})
    elseif(UNIX OR ANDROID_PLATFORM)
        set(SMTG_LINUX TRUE CACHE INTERNAL \${SMTG_PLATFORM_DETECTION_COMMENT})
    elseif(WIN32)
        set(SMTG_WIN TRUE CACHE INTERNAL \${SMTG_PLATFORM_DETECTION_COMMENT})
    endif(APPLE)")
    set(_crlf_new "if(WIN32 OR CMAKE_SYSTEM_NAME STREQUAL \"Windows\")
        set(SMTG_WIN TRUE CACHE INTERNAL \${SMTG_PLATFORM_DETECTION_COMMENT})
    elseif(APPLE)
        set(SMTG_MAC TRUE CACHE INTERNAL \${SMTG_PLATFORM_DETECTION_COMMENT})
    elseif(UNIX OR ANDROID_PLATFORM)
        set(SMTG_LINUX TRUE CACHE INTERNAL \${SMTG_PLATFORM_DETECTION_COMMENT})
    endif()")
    string(FIND "\${_d}" "\${_crlf_old}" _pos)
    if(NOT _pos EQUAL -1)
        string(REPLACE "\${_crlf_old}" "\${_crlf_new}" _d "\${_d}")
        file(WRITE "${_detect}" "\${_d}")
        message(STATUS "EpVst3Install: platform detection prefers windows")
    endif()
endif()
