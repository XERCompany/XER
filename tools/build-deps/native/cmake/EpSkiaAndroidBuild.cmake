# ninja for the Android Skia static archive.
if(NOT SKIA_SRC OR NOT OUT OR NOT NINJA)
    message(FATAL_ERROR "EpSkiaAndroidBuild: SKIA_SRC/OUT/NINJA required")
endif()

execute_process(
    COMMAND "${NINJA}" -C "${OUT}" -j8 libskia.a
    WORKING_DIRECTORY "${SKIA_SRC}"
    RESULT_VARIABLE _rc)
if(NOT _rc EQUAL 0)
    file(GLOB _core_libs "${OUT}/libskia.a" "${OUT}/obj/libskia.a")
    if(_core_libs)
        message(WARNING "EpSkiaAndroidBuild: ninja returned ${_rc}; core skia archive exists, continuing")
    else()
        message(FATAL_ERROR "EpSkiaAndroidBuild: ninja failed (${_rc})")
    endif()
endif()
