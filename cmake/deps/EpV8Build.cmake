include(${CMAKE_CURRENT_LIST_DIR}/EpCleanPath.cmake)
# EpV8Build.cmake — ninja build of the v8 monolith.
#
#   cmake -DOUT=<gn out dir> -DNINJA=<ninja.exe> -DLLVM=<llvm root>
#         -DPYTHON_DIR=<python313 dir> -P EpV8Build.cmake

if(NOT OUT OR NOT NINJA)
    message(FATAL_ERROR "EpV8Build: OUT/NINJA required")
endif()

set(ENV{PATH} "${LLVM}/bin${XER_HOST_PATHSEP}${PYTHON_DIR}${XER_HOST_PATHSEP}${XER_EP_PATH_TAIL}")
set(ENV{DEPOT_TOOLS_WIN_TOOLCHAIN} "0")
set(ENV{TMP} "C:/tmp")
set(ENV{TEMP} "C:/tmp")

message(STATUS "EpV8Build: ninja v8_monolith (long)")
# -j8: giant torque-generated TUs take ~2-3 GB RAM per clang-cl; keep
# headroom below full nproc parallelism on a 32 GB box.
execute_process(
    COMMAND "${NINJA}" -C "${OUT}" -j8 v8_monolith
    RESULT_VARIABLE _rc)
if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "EpV8Build: ninja failed (${_rc})")
endif()
message(STATUS "EpV8Build: done")
