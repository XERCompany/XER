include(${CMAKE_CURRENT_LIST_DIR}/EpCleanPath.cmake)
# EpSkiaBuild.cmake — ninja for the skia static archives.
#
#   cmake -DSKIA_SRC=<checkout> -DOUT=<out dir> -DNINJA=<ninja.exe>
#         -DLLVM=<llvm root> -P EpSkiaBuild.cmake

if(NOT SKIA_SRC OR NOT OUT OR NOT NINJA)
    message(FATAL_ERROR "EpSkiaBuild: SKIA_SRC/OUT/NINJA required")
endif()

file(TO_NATIVE_PATH "${LLVM}/bin" _llvmbin)
# <out>/../shim holds the python3.exe copy from EpSkiaGen — ninja actions
# (gen/skia.h) re-run `gn desc`, whose exec_script()s spawn python3.
# PYTHON_DIR must ride too: the copied exe resolves python313.dll via PATH.
set(ENV{PATH} "${_llvmbin}${XER_HOST_PATHSEP}${OUT}/../shim${XER_HOST_PATHSEP}${PYTHON_DIR}${XER_HOST_PATHSEP}${XER_EP_PATH_TAIL}")
set(ENV{MSYS2_ARG_CONV_EXCL} "*")
set(ENV{TMP} "C:/tmp")
set(ENV{TEMP} "C:/tmp")

# -k 0: the icu-flavored skunicode module and a few optional tools can
# still fail on this toolchain — they are not linked by consumers.
execute_process(
    COMMAND "${NINJA}" -C "${OUT}" -k 0 -j8
    WORKING_DIRECTORY "${SKIA_SRC}"
    RESULT_VARIABLE _rc)
if(NOT _rc EQUAL 0)
    # ninja -k 0 intentionally keeps going through optional modules that
    # are not linked into the XER consumer (notably ICU-flavored skunicode
    # pieces). Those failures still make ninja return non-zero, so the
    # success criterion is the core archive the install step exports.
    file(GLOB _core_libs "${OUT}/skia.lib" "${OUT}/libskia.a"
         "${OUT}/obj/skia.lib" "${OUT}/obj/libskia.a")
    if(_core_libs)
        message(WARNING "EpSkiaBuild: ninja returned ${_rc}; core skia archive exists, continuing")
    else()
        message(FATAL_ERROR "EpSkiaBuild: ninja failed (${_rc})")
    endif()
endif()
message(STATUS "EpSkiaBuild: done")
