include(${CMAKE_CURRENT_LIST_DIR}/EpCleanPath.cmake)
# EpV8Fetch.cmake — download stage for the v8 ExternalProject.
#
#   cmake -DWORK=<gclient root>
#         -DDEPOT_TOOLS=<depot_tools dir>
#         -DPYTHON_DIR=<python313 dir>
#         -DREV=<v8 ref>
#         -P EpV8Fetch.cmake
#
# V8 has no standalone git fetch — its third_party deps (build, buildtools,
# icu, ...) are resolved by `gclient sync` from the depot_tools suite.
# The run is resumable: a partially synced tree just continues.

if(NOT WORK OR NOT DEPOT_TOOLS)
    message(FATAL_ERROR "EpV8Fetch: WORK/DEPOT_TOOLS required")
endif()
if(NOT PWSH_DIR)
    set(PWSH_DIR "${WORK}/../../toolchains/powershell")
endif()

find_program(_git git)
if(NOT _git)
    message(FATAL_ERROR "EpV8Fetch: git not on PATH")
endif()

file(MAKE_DIRECTORY "${WORK}" "${WORK}/shim")

# depot_tools wants `python3`; the machine only ships python.exe —
# a one-line .bat shim closes the gap.
string(REPLACE "/" "\\" _py "${PYTHON_DIR}/python.exe")
file(WRITE "${WORK}/shim/python3.bat"
"@echo off\r\n\"${_py}\" %*\r\n")

if(NOT REV)
    set(REV "refs/branch-heads/12.4")
endif()

# .gclient — v8 solution pinned to a milestone branch, win deps included.
file(WRITE "${WORK}/.gclient"
"solutions = [
  {
    \"name\": \"v8\",
    \"url\": \"https://chromium.googlesource.com/v8/v8.git@${REV}\",
    \"deps_file\": \"DEPS\",
    \"managed\": False,
    \"custom_deps\": {
      \"v8/test/mozilla/data\": None,
      \"v8/test/test262/data\": None,
      \"v8/test/test262/harness\": None,
      \"v8/test/wasm-js/data\": None,
      \"v8/test/benchmarks/data\": None,
      \"v8/tools/swarming_clients\": None,
    },
    \"custom_vars\": {
      \"checkout_instrumented_libraries\": False,
      \"checkout_v8_perf_tools\": False,
    },
  },
]
target_os = [\"win\"]
")

if(NOT EXISTS "${DEPOT_TOOLS}/.git")
    message(STATUS "EpV8Fetch: cloning depot_tools")
    execute_process(
        COMMAND "${_git}" clone --depth=1
                https://chromium.googlesource.com/chromium/tools/depot_tools.git
                "${DEPOT_TOOLS}"
        RESULT_VARIABLE _rc)
    if(NOT _rc EQUAL 0)
        message(FATAL_ERROR "EpV8Fetch: depot_tools clone failed")
    endif()
endif()

# Environment: no toolchain bootstrap (we drive xwin via gn args), system
# python through the shim, telemetry and auto-updates off.
set(ENV{DEPOT_TOOLS_UPDATE} "0")
set(ENV{DEPOT_TOOLS_WIN_TOOLCHAIN} "0")
set(ENV{DEPOT_TOOLS_BOOTSTRAP_PYTHON3} "0")
set(ENV{GCLIENT_SUPPRESS_GIT_VERSION_WARNING} "1")
set(ENV{VPYTHON_BYPASS} "manually managed python not supported")
set(ENV{PYTHONDONTWRITEBYTECODE} "1")
set(ENV{TMP} "C:/tmp")
set(ENV{TEMP} "C:/tmp")
set(ENV{PATH} "${DEPOT_TOOLS}${XER_HOST_PATHSEP}${WORK}/shim${XER_HOST_PATHSEP}${PYTHON_DIR}${XER_HOST_PATHSEP}${PWSH_DIR}${XER_HOST_PATHSEP}C:/Windows/System32${XER_HOST_PATHSEP}${XER_EP_PATH_TAIL}")

# Already synced? Skip — EpV8Gen mutates the checkout (gn shims, BUILD.gn
# patches), so gclient sync always fails on the dirty tree afterwards.
# To refetch, delete ${WORK}/v8.
if(EXISTS "${WORK}/v8/BUILD.gn")
    message(STATUS "EpV8Fetch: v8 sources already present, skipping sync")
    return()
endif()

message(STATUS "EpV8Fetch: gclient sync (long — ~10GB on first run)")
execute_process(
    COMMAND "${PYTHON_DIR}/python.exe" "${DEPOT_TOOLS}/gclient.py"
            sync --no-history -D -j8 --nohooks
    WORKING_DIRECTORY "${WORK}"
    RESULT_VARIABLE _rc)
if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "EpV8Fetch: gclient sync failed (${_rc})")
endif()
message(STATUS "EpV8Fetch: v8 sources ready")
