# Copies SRC into DST like `cmake -E copy_directory`, but retries a few
# times: Windows Defender/SearchIndex briefly locks freshly-written
# files (notably ~200 MB libcef.dll), which aborts a single-shot copy
# with "Permission denied".
#   cmake -D SRC=<dir> -D DST=<dir> -P CopyDirRetry.cmake
#
# Lock-tolerant strategy: copy file-by-file with copy_if_different (so
# unchanged payloads never touch the disk — and never trip the lock at
# all), and when a changed file cannot be overwritten because a running
# process holds it open, RENAME the locked file out of the way first
# (Windows permits renaming in-use images within the same volume even
# though it forbids overwriting them) and write the fresh copy in its
# place. The running process keeps its old image via the rename; new
# launches pick up the fresh binaries. Renamed leftovers matching
# "*.xerold-*" are best-effort cleaned once their processes exit.
foreach(_try RANGE 1 2)
    if(NOT EXISTS "${SRC}")
        message(FATAL_ERROR "copy source ${SRC} does not exist")
    endif()
    file(GLOB_RECURSE _rel_files RELATIVE "${SRC}" LIST_DIRECTORIES false
         "${SRC}/*")
    set(_hard_failures "")
    set(_copied 0)
    set(_renamed_aside 0)
    foreach(_rel IN LISTS _rel_files)
        set(_src_file "${SRC}/${_rel}")
        set(_dst_file "${DST}/${_rel}")
        get_filename_component(_dst_parent "${_dst_file}" DIRECTORY)
        if(NOT IS_DIRECTORY "${_dst_parent}")
            file(MAKE_DIRECTORY "${_dst_parent}")
        endif()
        execute_process(
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                    "${_src_file}" "${_dst_file}"
            RESULT_VARIABLE _rc OUTPUT_QUIET ERROR_QUIET)
        if(NOT _rc EQUAL 0)
            # Locked target? Move it aside, then the fresh copy has a
            # free path. A stale *.xerold-* from an earlier build goes
            # first — deletion is best-effort (it may itself be locked
            # by the same still-running process, which is fine: the
            # unique suffix keeps renames collision-free).
            string(MD5 _suffix "${_dst_file}${_try}")
            string(SUBSTRING "${_suffix}" 0 8 _suffix)
            set(_aside "${_dst_file}.xerold-${_suffix}")
            file(REMOVE "${_aside}")
            file(RENAME "${_dst_file}" "${_aside}")
            if(EXISTS "${_aside}")
                set(_renamed_aside 1)
            endif()
            execute_process(
                COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                        "${_src_file}" "${_dst_file}"
                RESULT_VARIABLE _rc2 OUTPUT_QUIET ERROR_QUIET)
            if(_rc2 EQUAL 0)
                set(_copied 1)
            else()
                set(_hard_failures "${_hard_failures}${_rel};")
            endif()
        else()
            set(_copied 1)
        endif()
    endforeach()
    if(NOT _hard_failures)
        # Best-effort sweep of aside-renamed leftovers whose processes
        # have since exited — never fatal when still locked.
        file(GLOB _leftovers "${DST}/*.xerold*")
        foreach(_old IN LISTS _leftovers)
            file(REMOVE "${_old}")
        endforeach()
        message(STATUS "Copied ${SRC} -> ${DST}")
        return()
    endif()
    execute_process(COMMAND "${CMAKE_COMMAND}" -E sleep 2)
endforeach()

# Persistent failure is usually a running exe from the bin dir holding
# CEF DLLs / link outputs open. Best-effort: list the known lockers
# whose image path is under DST so the error message names the culprit.
# Everything here is diagnostics — it must never change the outcome
# (the build still fails with FATAL_ERROR, just with a better message).
set(_lock_hint "")
if(WIN32)
    # Trailing separator so a sibling dir ('<dst>_old\...') can't
    # prefix-match — only processes rooted inside DST count. Strip
    # any trailing separators first so we don't emit 'dir\\'.
    string(REGEX REPLACE "[/\\]+$" "" _dst "${DST}")
    file(TO_NATIVE_PATH "${_dst}/" _dst_native)
    string(REPLACE "'" "''" _dst_ps "${_dst_native}")
    # Name-filter via -in: `Get-Process -Name a,b,c` writes a
    # non-terminating error per missing name, which makes powershell
    # -Command exit 1 even when it found matches.
    set(_ps "$names='video_editor','xer_engine_ui_render','xer_browser_shell','XBrowser','XERVacUI','Editor','XER_VST3_CEF'; Get-Process | Where-Object { $names -contains $_.ProcessName } | Where-Object { try { $_.Path.StartsWith('${_dst_ps}', 'OrdinalIgnoreCase') } catch { $false } } | ForEach-Object { \"$($_.ProcessName).exe (PID $($_.Id))\" }")
    execute_process(
        COMMAND powershell -NoProfile -NonInteractive -Command "${_ps}"
        RESULT_VARIABLE _ps_rc
        OUTPUT_VARIABLE _suspects
        ERROR_QUIET
        TIMEOUT 15)
    # Deliberately keyed on output, not _ps_rc — best effort either way.
    if(_suspects)
        string(STRIP "${_suspects}" _suspects)
        string(REPLACE "\n" "; " _suspects "${_suspects}")
        set(_lock_hint " - likely locked by: ${_suspects}; run Build.ps1 (kills locks) or Stop-Process manually")
    endif()
endif()
message(FATAL_ERROR "copy_directory ${SRC} -> ${DST} failed after retries${_lock_hint}")
