include(${CMAKE_CURRENT_LIST_DIR}/EpCleanPath.cmake)
# cef build phase: resume automate-git with --no-update so it skips straight
# to gn gen + ninja. Target 'cefsimple' transitively builds libcef itself;
# --minimal-distrib then assembles the binary_distrib tree the install phase
# consumes. Hours-long on a cold checkout; incremental on resume.
#
# GN args rationale:
#   is_official_build=true   release codegen, no per-TU symbols (linker RAM)
#   use_thin_lto=false       thinlto link needs 24GB+ RAM — too fragile here
#   chrome_pgo_phase=0       no profile-guided optimization passes
#   symbol_level=0           strip symbols entirely — halve link time/memory
#   use_thin_lto/blink symbols etc are chromium-internal; nothing here makes
#   chromium use prefix libraries — it vendor-builds its own third_party.

if(NOT EXISTS "${WORK}/chromium_git/chromium/src/cef")
    message(FATAL_ERROR "chromium checkout missing — run the cef sync phase first")
endif()

file(TO_CMAKE_PATH "${WORK}/depot_tools" depot_tools)
if(CMAKE_HOST_WIN32)
    set(ENV{PATH} "${depot_tools};$ENV{PATH}")
else()
    set(ENV{PATH} "${depot_tools}:$ENV{PATH}")
endif()
set(ENV{DEPOT_TOOLS_WIN_TOOLCHAIN} "1")
set(ENV{DEPOT_TOOLS_UPDATE} "0")
set(ENV{CEF_USE_GN} "1")
set(ENV{GN_DEFINES} "is_official_build=true use_thin_lto=false chrome_pgo_phase=0 symbol_level=0 is_debug=false target_cpu=\"x64\"")
set(ENV{GYP_MSVS_VERSION} "2022")

# Localized-windows repair: cef's exec_util decodes subprocess output as
# strict utf-8, but clang diagnostics carry cp1252 smart quotes (0x91/0x92).
# Patch to errors='replace' — idempotent, applies to fresh checkouts too.
set(exec_util "${WORK}/chromium_git/chromium/src/cef/tools/exec_util.py")
if(EXISTS "${exec_util}")
    file(READ "${exec_util}" exec_util_src)
    string(REPLACE "err.decode('utf-8')" "err.decode('utf-8', errors='replace')"
        exec_util_src "${exec_util_src}")
    string(REPLACE "out.decode('utf-8')" "out.decode('utf-8', errors='replace')"
        exec_util_src "${exec_util_src}")
    file(WRITE "${exec_util}" "${exec_util_src}")
endif()

set(automate "${WORK}/cef-src/tools/automate/automate-git.py")
message(STATUS "[cef] building chromium+cef (hours on a cold build)")
execute_process(
    COMMAND "${PYTHON}" "${automate}"
        "--download-dir=${WORK}/chromium_git"
        "--depot-tools-dir=${WORK}/depot_tools"
        "--branch=${CEF_BRANCH}"
        "--checkout=${CEF_COMMIT}"
        "--chromium-checkout=${CHROMIUM_COMMIT}"
        --no-chromium-history
        --no-update --force-build --force-distrib
        --no-debug-build --x64-build --minimal-distrib
        "--build-target=cefsimple"
    RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
    message(FATAL_ERROR "cef build failed: ${rc} — re-run the build to resume")
endif()
