include(${CMAKE_CURRENT_LIST_DIR}/EpCleanPath.cmake)
# Downloads the self-contained gperf release tarball, overlays the
# hand-written cmake build, compiles and installs into the prefix.
if(NOT EXISTS "${WORK}/gperf.tar.gz")
    file(DOWNLOAD "${URL}" "${WORK}/gperf.tar.gz" STATUS st)
    list(GET st 0 rc)
    if(NOT rc EQUAL 0)
        message(FATAL_ERROR "gperf download failed: ${st}")
    endif()
endif()
if(NOT EXISTS "${WORK}/src/configure")
    file(ARCHIVE_EXTRACT INPUT "${WORK}/gperf.tar.gz" DESTINATION "${WORK}/x")
    file(GLOB dirs "${WORK}/x/gperf-*")
    list(GET dirs 0 root)
    file(RENAME "${root}" "${WORK}/src")
    file(COPY "${OVERLAY}" DESTINATION "${WORK}/src")
endif()
if(NOT EXISTS "${WORK}/build/gperf.exe")
    set(ENV{PATH} "${LLVM_BIN};${XER_EP_PATH_TAIL}")
    execute_process(
        COMMAND cmake -G Ninja -S "${WORK}/src" -B "${WORK}/build"
            -DCMAKE_SYSTEM_VERSION=10.0
            "-DCMAKE_TOOLCHAIN_FILE=${TOOLCHAIN_FILE}"
            -DCMAKE_BUILD_TYPE=Release
            "-DCMAKE_MAKE_PROGRAM=${NINJA_EXE}"
        RESULT_VARIABLE rc)
    if(NOT rc EQUAL 0)
        message(FATAL_ERROR "gperf configure failed")
    endif()
    execute_process(COMMAND cmake --build "${WORK}/build" RESULT_VARIABLE rc)
    if(NOT rc EQUAL 0)
        message(FATAL_ERROR "gperf build failed")
    endif()
endif()
file(MAKE_DIRECTORY "${PREFIX}/bin")
file(COPY "${WORK}/build/gperf.exe" DESTINATION "${PREFIX}/bin")
message(STATUS "gperf installed into prefix")
