# ep_cmake configure wrapper: injects toolchain bin dirs into PATH so
# find_program-based detection (nasm for libaom et al) works, then runs the
# real cmake configure. Per-dep defines arrive as a file path in DEFINES to
# dodge semicolon splitting inside ExternalProject command lines.
set(ENV{PATH} "${NASM_DIR};${NINJA_DIR};${LLVM_BIN};$ENV{PATH}")
set(defs "")
if(EXISTS "${DEFINES}")
    file(STRINGS "${DEFINES}" defs)
endif()
execute_process(
    COMMAND "${CMAKE_COMMAND}" -G Ninja -S "${SOURCE_DIR}" -B "${BINARY_DIR}"
        -DCMAKE_SYSTEM_VERSION=10.0
        "-DCMAKE_TOOLCHAIN_FILE=${TOOLCHAIN_FILE}"
        -DCMAKE_BUILD_TYPE=Release
        -DBUILD_SHARED_LIBS=OFF
        -DBUILD_TESTING=OFF
        "-DCMAKE_INSTALL_PREFIX=${INSTALL_PREFIX}"
        "-DCMAKE_MAKE_PROGRAM=${NINJA_EXE}"
        ${defs}
    RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
    message(FATAL_ERROR "configure failed: ${rc}")
endif()
