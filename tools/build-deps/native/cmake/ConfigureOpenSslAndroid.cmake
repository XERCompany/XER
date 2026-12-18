# Configure OpenSSL for Android. Required definitions: SOURCE_DIR, BINARY_DIR,
# PREFIX, NDK, ABI, API.
if(NOT SOURCE_DIR OR NOT BINARY_DIR OR NOT PREFIX OR NOT NDK OR NOT ABI OR NOT API)
    message(FATAL_ERROR "ConfigureOpenSslAndroid: missing required paths")
endif()

if(ABI STREQUAL "arm64-v8a")
    set(_target android-arm64)
elseif(ABI STREQUAL "armeabi-v7a")
    set(_target android-arm)
elseif(ABI STREQUAL "x86_64")
    set(_target android-x86_64)
else()
    set(_target android-x86)
endif()

file(MAKE_DIRECTORY "${BINARY_DIR}")
set(ENV{ANDROID_NDK_HOME} "${NDK}")
set(ENV{ANDROID_NDK_ROOT} "${NDK}")
file(GLOB _ndk_prebuilt LIST_DIRECTORIES true "${NDK}/toolchains/llvm/prebuilt/*")
if(_ndk_prebuilt)
    list(GET _ndk_prebuilt 0 _ndk_host)
    set(ENV{PATH} "${_ndk_host}/bin:$ENV{PATH}")
endif()
execute_process(
    COMMAND perl "${SOURCE_DIR}/Configure" "${_target}"
            "-D__ANDROID_API__=${API}"
            "--prefix=${PREFIX}" "--openssldir=${PREFIX}/ssl"
            no-shared no-tests no-docs no-apps
    WORKING_DIRECTORY "${BINARY_DIR}"
    RESULT_VARIABLE _rc)
if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "OpenSSL Configure failed (${_rc})")
endif()
