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
set(ENV{PATH} "${_llvmbin};${OUT}/../shim;${PYTHON_DIR};${XER_EP_PATH_TAIL}")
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
    message(FATAL_ERROR "EpSkiaBuild: ninja failed (${_rc})")
endif()
message(STATUS "EpSkiaBuild: done")
