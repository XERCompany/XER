include(${CMAKE_CURRENT_LIST_DIR}/EpCleanPath.cmake)
# cef build phase: automate-git with --no-update so it never touches the
# chromium sync — it only applies the cef patchset, runs gn gen, ninja and
# assembles the minimal distrib. Hours-long cold; incremental on resume.
#
# GN args rationale:
#   is_official_build=true   release codegen, no per-TU symbols (linker RAM)
#   use_thin_lto=false       thinlto link needs 24GB+ RAM — too fragile here
#   chrome_pgo_phase=0       no profile-guided optimization passes
#   symbol_level=0           strip symbols entirely — halve link time/memory
#   is_component_build=true  split libraries the XER architecture wants:
#                            base/media/blink/content ship as separate dlls
#                            under libcef.dll instead of one monolith
#
# Expected -D vars: WORK, CHROMIUM_WORK, CEF_BRANCH, CEF_COMMIT, CHROMIUM_COMMIT, PYTHON

if(NOT EXISTS "${CHROMIUM_WORK}/chromium/src/cef")
    message(FATAL_ERROR "cef overlay missing — run the cef configure phase first")
endif()

file(TO_CMAKE_PATH "${CHROMIUM_WORK}/depot_tools" depot_tools)
if(CMAKE_HOST_WIN32)
    set(ENV{PATH} "${depot_tools};$ENV{PATH}")
else()
    set(ENV{PATH} "${depot_tools}:$ENV{PATH}")
endif()
set(ENV{DEPOT_TOOLS_WIN_TOOLCHAIN} "0")
set(ENV{DEPOT_TOOLS_UPDATE} "0")
set(ENV{CEF_USE_GN} "1")
set(ENV{GN_DEFINES} "is_official_build=true use_thin_lto=false chrome_pgo_phase=0 symbol_level=0 is_debug=false is_component_build=true use_system_freetype=true use_system_harfbuzz=true use_system_libjpeg=true target_cpu=\"x64\"")
set(ENV{GYP_MSVS_VERSION} "2022")

set(automate "${CHROMIUM_WORK}/chromium/src/cef/tools/automate/automate-git.py")
message(STATUS "[cef] patching + gn + ninja (hours on a cold build)")
execute_process(
    COMMAND "${PYTHON}" "${automate}"
        "--download-dir=${CHROMIUM_WORK}"
        "--depot-tools-dir=${CHROMIUM_WORK}/depot_tools"
        "--branch=${CEF_BRANCH}"
        "--checkout=${CEF_COMMIT}"
        "--chromium-checkout=${CHROMIUM_COMMIT}"
        --no-chromium-history
        --no-update --fast-update --force-build --force-distrib
        --no-debug-build --x64-build --minimal-distrib
        "--build-target=cefsimple"
    RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
    message(FATAL_ERROR "cef build failed: ${rc} — re-run the build to resume")
endif()
