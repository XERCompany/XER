# OpenEXR always adds website/src as a compile check when libraries are enabled.
# That example executable is not part of the Android library surface and breaks
# static cross-build dependency ordering, so remove it for the NDK superbuild.
if(NOT SRC)
    message(FATAL_ERROR "PatchOpenExrAndroid: SRC is required")
endif()
set(_file "${SRC}/CMakeLists.txt")
file(READ "${_file}" _content)
string(REPLACE "if (OPENEXR_BUILD_LIBS AND NOT OPENEXR_IS_SUBPROJECT)\n  # Even if not building the website, still make sure the website example code compiles.\n  add_subdirectory(website/src)\nendif()" "if(FALSE)\nendif()" _content "${_content}")
file(WRITE "${_file}" "${_content}")
