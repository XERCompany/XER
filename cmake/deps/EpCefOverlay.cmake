include(${CMAKE_CURRENT_LIST_DIR}/EpCleanPath.cmake)
# cef overlay phase: place the pinned cef source into the chromium tree at
# src/cef (cef builds in-tree — it patches and extends chromium), apply the
# localized-windows repairs automate-git needs, and pre-write the GN args.
# The chromium tree itself is fully provisioned by the chromium EP — this
# phase never syncs chromium.
#
# Expected -D vars: WORK (cef ep work root), CEF_COMMIT, CHROMIUM_WORK

if(NOT DEFINED WORK OR NOT DEFINED CEF_COMMIT OR NOT DEFINED CHROMIUM_WORK)
    message(FATAL_ERROR "EpCefOverlay: WORK, CEF_COMMIT, CHROMIUM_WORK required")
endif()

set(src "${CHROMIUM_WORK}/chromium/src")
if(NOT EXISTS "${src}/BUILD.gn")
    message(FATAL_ERROR "chromium tree missing — build the chromium EP first")
endif()

# Pinned shallow cef fetch straight into the chromium tree.
if(NOT EXISTS "${src}/cef/tools/patcher.py")
    message(STATUS "[cef] fetching pinned cef ${CEF_COMMIT} into chromium tree")
    if(EXISTS "${src}/cef")
        file(REMOVE_RECURSE "${src}/cef")
    endif()
    file(MAKE_DIRECTORY "${src}/cef")
    execute_process(COMMAND git -C "${src}/cef" init RESULT_VARIABLE rc)
    execute_process(COMMAND git -C "${src}/cef" remote add origin https://github.com/chromiumembedded/cef.git)
    execute_process(COMMAND git -C "${src}/cef" fetch --depth 1 origin ${CEF_COMMIT} RESULT_VARIABLE rc)
    if(NOT rc EQUAL 0)
        file(REMOVE_RECURSE "${src}/cef")
        message(FATAL_ERROR "cef fetch failed: ${rc}")
    endif()
    execute_process(COMMAND git -C "${src}/cef" checkout -q -f FETCH_HEAD RESULT_VARIABLE rc)
    if(NOT rc EQUAL 0)
        message(FATAL_ERROR "cef checkout failed: ${rc}")
    endif()
endif()

# Localized-windows repair: cef's exec_util decodes subprocess output as
# strict utf-8, but clang diagnostics carry cp1252 smart quotes (0x91/0x92).
set(exec_util "${src}/cef/tools/exec_util.py")
if(EXISTS "${exec_util}")
    file(READ "${exec_util}" exec_util_src)
    string(REPLACE "err.decode('utf-8')" "err.decode('utf-8', errors='replace')"
        exec_util_src "${exec_util_src}")
    string(REPLACE "out.decode('utf-8')" "out.decode('utf-8', errors='replace')"
        exec_util_src "${exec_util_src}")
    file(WRITE "${exec_util}" "${exec_util_src}")
endif()

message(STATUS "[cef] overlay phase complete")
