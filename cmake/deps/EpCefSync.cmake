include(${CMAKE_CURRENT_LIST_DIR}/EpCleanPath.cmake)
# cef sync phase: bootstrap depot_tools, clone the pinned CEF source, then
# fetch the pinned Chromium checkout and apply the CEF patchset. Chromium
# self-hosts its third_party deps and hermetic MSVC/SDK cipd packages inside
# the checkout â€” there is no supported way to make it link the XER prefix
# libraries, so the prefix contract applies only to the outer wrapper layer
# (libcef_dll_wrapper + XER_Cef*) that consumes the resulting artifacts.
#
# Expected -D vars:
#   WORK        ep work root (depot_tools/, cef-src/, chromium_git/ live here)
#   CEF_COMMIT  pinned cef.git commit
#   CEF_BRANCH  cef branch number matching the chromium milestone (e.g. 8078)
#   PYTHON      python3 executable for automate-git.py
#
# Resume contract: this script is idempotent. depot_tools and cef-src are
# cloned once; the automate-git sync is re-entrant â€” gclient continues an
# interrupted checkout. Network drops therefore resume rather than restart.

if(NOT EXISTS "${WORK}/depot_tools/gclient.bat")
    # full clone, never shallow: cef pins an exact depot_tools commit in
    # CHROMIUM_BUILD_COMPATIBILITY.txt and automate-git checks it out —
    # a depth-1 clone lacks that object and fails with exit 128.
    message(STATUS "[cef] cloning depot_tools (bootstrap toolchain piece)")
    execute_process(
        COMMAND git clone https://chromium.googlesource.com/chromium/tools/depot_tools.git "${WORK}/depot_tools"
        RESULT_VARIABLE rc)
    if(NOT rc EQUAL 0)
        message(FATAL_ERROR "depot_tools clone failed: ${rc}")
    endif()
endif()

# depot_tools must lead PATH: it provides gclient/gn helpers and its own python.
file(TO_CMAKE_PATH "${WORK}/depot_tools" depot_tools)
if(CMAKE_HOST_WIN32)
    set(ENV{PATH} "${depot_tools};$ENV{PATH}")
else()
    set(ENV{PATH} "${depot_tools}:$ENV{PATH}")
endif()
# Never hunt for a real Visual Studio: chromium sync hooks fetch the hermetic
# MSVC + Windows SDK cipd packages into the checkout instead.
set(ENV{DEPOT_TOOLS_WIN_TOOLCHAIN} "1")
# Skip depot_tools self-update noise mid-build; the checkout is the pin.
set(ENV{DEPOT_TOOLS_UPDATE} "0")

# Version-skew repair: the pinned depot_tools moved the python wrapper into
# python-bin/ and no longer ships root python3.bat, while cef 8078's
# automate-git still invokes exactly that path. Recreate the bootstrap
# pieces the root wrapper needs: the reldir pointer at the cipd python and
# a root forwarder bat. Idempotent - skipped when upstream ships the file.
if(CMAKE_HOST_WIN32 AND EXISTS "${WORK}/depot_tools/python-bin/python3.bat"
   AND NOT EXISTS "${WORK}/depot_tools/python3.bat")
    message(STATUS "[cef] shimming depot_tools python3.bat (version skew)")
    if(EXISTS "${WORK}/depot_tools/.cipd_bin/3.11/bin/python3.exe")
        file(WRITE "${WORK}/depot_tools/python3_bin_reldir.txt" ".cipd_bin\3.11\bin\r\n")
    endif()
    file(WRITE "${WORK}/depot_tools/python3.bat"
        "@echo off\r\ncall \"%~dp0python-bin\python3.bat\" %*\r\n")
endif()

if(NOT EXISTS "${WORK}/cef-src/tools/automate/automate-git.py")
    # Pinned shallow fetch (same pattern as the skia EP): the full cef
    # history is ~1GB and worthless here — automate-git only needs the
    # pinned tooling plus patchset.
    message(STATUS "[cef] fetching pinned cef source ${CEF_COMMIT}")
    file(MAKE_DIRECTORY "${WORK}/cef-src")
    execute_process(COMMAND git -C "${WORK}/cef-src" init RESULT_VARIABLE rc)
    execute_process(COMMAND git -C "${WORK}/cef-src" remote add origin https://github.com/chromiumembedded/cef.git)
    execute_process(COMMAND git -C "${WORK}/cef-src" fetch --depth 1 origin ${CEF_COMMIT} RESULT_VARIABLE rc)
    if(NOT rc EQUAL 0)
        file(REMOVE_RECURSE "${WORK}/cef-src")
        message(FATAL_ERROR "cef fetch failed: ${rc}")
    endif()
    execute_process(COMMAND git -C "${WORK}/cef-src" checkout FETCH_HEAD RESULT_VARIABLE rc)
    if(NOT rc EQUAL 0)
        message(FATAL_ERROR "cef checkout failed: ${rc}")
    endif()
endif()

# automate-git clones cef again inside the download dir — that inner copy is
# what gets pinned by --checkout; cef-src here is only the tooling source.
set(automate "${WORK}/cef-src/tools/automate/automate-git.py")
message(STATUS "[cef] chromium sync: branch ${CEF_BRANCH} (this downloads ~30GB on first run)")
execute_process(
    COMMAND "${PYTHON}" "${automate}"
        "--download-dir=${WORK}/chromium_git"
        "--depot-tools-dir=${WORK}/depot_tools"
        "--branch=${CEF_BRANCH}"
        "--checkout=${CEF_COMMIT}"
        "--chromium-checkout=${CHROMIUM_COMMIT}"
        --no-chromium-history
        --no-build --no-distrib --x64-build
    RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
    message(FATAL_ERROR "automate-git sync failed: ${rc} â€” re-run the build to resume")
endif()
