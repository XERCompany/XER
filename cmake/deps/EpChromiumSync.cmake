include(${CMAKE_CURRENT_LIST_DIR}/EpCleanPath.cmake)
# chromium sync phase: provision the pinned chromium source tree directly —
# no automate-git. depot_tools full clone pinned to the cef-compatible commit,
# shallow fetch of the chromium tag, then gclient sync of all DEPS subrepos
# (v8, skia, angle, dawn, ...) which are separate git repositories. This phase
# only materializes SOURCE; patching for prefix libraries and hook execution
# live in the patch phase, compilation in the cef EP.
#
# Expected -D vars:
#   WORK              ep work root (depot_tools/, chromium/ live here)
#   CHROMIUM_TAG      refs/tags/<version> ref — NEVER a bare hash, shallow
#                     fetch needs the ref name
#   DEPOT_TOOLS_PIN   exact depot_tools commit from cef compat file
#
# Resume contract: every step is idempotent. The shallow pack is reused,
# checkout resumes through git, gclient sync continues interrupted deps.
# A network drop therefore never restarts the ~30GB download from zero.

if(NOT DEFINED WORK OR NOT DEFINED CHROMIUM_TAG OR NOT DEFINED DEPOT_TOOLS_PIN)
    message(FATAL_ERROR "EpChromiumSync: WORK, CHROMIUM_TAG, DEPOT_TOOLS_PIN required")
endif()

set(dt "${WORK}/depot_tools")
set(src "${WORK}/chromium/src")

# -- 1. depot_tools: full clone (the pin is never in a shallow clone) --------
if(NOT EXISTS "${dt}/gclient.bat")
    message(STATUS "[chromium] cloning depot_tools")
    execute_process(
        COMMAND git clone https://chromium.googlesource.com/chromium/tools/depot_tools.git "${dt}"
        RESULT_VARIABLE rc)
    if(NOT rc EQUAL 0)
        message(FATAL_ERROR "depot_tools clone failed: ${rc}")
    endif()
endif()
# Pin it. checkout is cheap and idempotent.
execute_process(COMMAND git -C "${dt}" checkout -q ${DEPOT_TOOLS_PIN} RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
    message(FATAL_ERROR "depot_tools pin checkout failed: ${rc}")
endif()

# depot_tools leads PATH: provides gclient, python3 shim, gn helpers.
file(TO_CMAKE_PATH "${dt}" dt_path)
if(CMAKE_HOST_WIN32)
    set(ENV{PATH} "${dt_path};$ENV{PATH}")
else()
    set(ENV{PATH} "${dt_path}:$ENV{PATH}")
endif()
# 0 = do not look for a real Visual Studio; hooks fetch the hermetic
# MSVC + Windows SDK cipd packages into the checkout.
set(ENV{DEPOT_TOOLS_WIN_TOOLCHAIN} "0")
set(ENV{DEPOT_TOOLS_UPDATE} "0")
# cipd/vpython need to know windows is fine without a domain controller.
set(ENV{CHROME_HEADLESS} "1")
# Chromium paths exceed windows MAX_PATH deep in third_party; inject
# core.longpaths into every git child without touching any config file.
set(ENV{GIT_CONFIG_COUNT} "1")
set(ENV{GIT_CONFIG_KEY_0} "core.longpaths")
set(ENV{GIT_CONFIG_VALUE_0} "true")
if(CMAKE_HOST_WIN32)
    set(gclient_cmd "${dt}/gclient.bat")
else()
    set(gclient_cmd "${dt}/gclient")
endif()

# Version-skew repair: newer depot_tools moved the python wrapper into
# python-bin/ and dropped the root python3.bat that chromium-era scripts
# still invoke. Recreate the bootstrap pieces idempotently.
if(CMAKE_HOST_WIN32 AND EXISTS "${dt}/python-bin/python3.bat"
   AND NOT EXISTS "${dt}/python3.bat")
    message(STATUS "[chromium] shimming depot_tools python3.bat (version skew)")
    if(EXISTS "${dt}/.cipd_bin/3.11/bin/python3.exe")
        file(WRITE "${dt}/python3_bin_reldir.txt" ".cipd_bin\\3.11\\bin\r\n")
    endif()
    file(WRITE "${dt}/python3.bat" "@echo off\r\ncall \"%~dp0python-bin\\python3.bat\" %*\r\n")
endif()

# -- 2. chromium main repo: shallow pinned fetch -----------------------------
file(MAKE_DIRECTORY "${WORK}/chromium")
if(NOT EXISTS "${src}/.git/config")
    message(STATUS "[chromium] shallow fetch of ${CHROMIUM_TAG} (~1.4GB pack)")
    file(MAKE_DIRECTORY "${src}")
    execute_process(COMMAND git -C "${src}" init RESULT_VARIABLE rc)
    execute_process(COMMAND git -C "${src}" remote add origin https://chromium.googlesource.com/chromium/src.git)
    execute_process(
        COMMAND git -C "${src}" fetch --depth 1 origin ${CHROMIUM_TAG}
        RESULT_VARIABLE rc
        OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT rc EQUAL 0)
        message(FATAL_ERROR "chromium fetch failed: ${rc}\n${err}")
    endif()
endif()

# -- 3. checkout (materializes ~450k files; reuses existing on resume) -------
if(NOT EXISTS "${src}/.git/.xer_checkout_done")
    message(STATUS "[chromium] checkout (long on ntfs — 30-60min, resumable)")
    # an interrupted earlier attempt leaves index.lock behind — clear it
    file(REMOVE "${src}/.git/index.lock")
    execute_process(
        COMMAND git -C "${src}" -c core.longpaths=true checkout -f FETCH_HEAD
        RESULT_VARIABLE rc)
    if(NOT rc EQUAL 0)
        message(FATAL_ERROR "chromium checkout failed: ${rc}")
    endif()
    file(WRITE "${src}/.git/.xer_checkout_done" "done")
endif()

# -- 4. .gclient solution file: managed=False so gclient never moves the -----
# pinned src checkout, but still parses DEPS and syncs all subrepos.
set(gclient_file "${WORK}/chromium/.gclient")
file(WRITE "${gclient_file}" "solutions = [\n  {\n    'name': 'src',\n    'url': 'https://chromium.googlesource.com/chromium/src.git',\n    'managed': False,\n    'custom_deps': {
        'src/docs/website': None,
    },\n    'custom_vars': {\n      'checkout_nacl': False,\n      'checkout_oculus_sdk': False,\n      'checkout_openxr': False,\n      'checkout_libaom': True,\n      'checkout_re2': True,\n      'checkout_instrumented_libraries': False,\n    },\n    'safesync_url': '',\n  },\n]\ntarget_os = []\n")
if(CMAKE_HOST_WIN32)
    # newline convention for the gclient parser on windows is lenient, but
    # the file above is written with \n — python accepts both.
endif()

# -- 5. gclient sync: clone + checkout every DEPS subrepo (the bulk of the ---
# ~30GB). --no-history keeps deps shallow; --nohooks defers hook execution
# to the patch phase which runs after prefix-unbundle shims are in place.
if(NOT EXISTS "${WORK}/chromium/.xer_sync_done")
    message(STATUS "[chromium] gclient sync of DEPS subrepos (~28GB, resumable)")
    execute_process(
        COMMAND "${gclient_cmd}" sync --nohooks --no-history -j8
        WORKING_DIRECTORY "${WORK}/chromium"
        RESULT_VARIABLE rc
        OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT rc EQUAL 0)
        file(WRITE "${WORK}/chromium/.xer_sync_last_error" "${out}\n${err}")
        message(FATAL_ERROR "gclient sync failed: ${rc} — see .xer_sync_last_error")
    endif()
    file(WRITE "${WORK}/chromium/.xer_sync_done" "done")
endif()

message(STATUS "[chromium] sync phase complete")
