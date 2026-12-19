# Rename every defined global in celt0.lib with a celt011_ prefix: opus embeds
# a forked copy of celt with identical symbol names, and static linking pulls
# both. Undefined (libc) references must stay untouched, so the redefine list
# is generated from the archive itself — only T/D/B/R symbols are renamed.
if(NOT DEFINED NM OR NOT DEFINED OBJCOPY OR NOT DEFINED LIB)
    message(FATAL_ERROR "NM/OBJCOPY/LIB required")
endif()
execute_process(COMMAND "${NM}" "--defined-only" "${LIB}"
    OUTPUT_VARIABLE _nm OUTPUT_STRIP_TRAILING_WHITESPACE)
string(REPLACE "\n" ";" _nm_lines "${_nm}")
set(_args "")
foreach(_line IN LISTS _nm_lines)
    # nm lines look like: <addr> <type> <name> — or "<archive member>:" headers
    if(_line MATCHES "^[0-9a-fA-F]+ [TtDdBbRrCc] ([A-Za-z_][A-Za-z_0-9]*)$")
        set(_sym "${CMAKE_MATCH_1}")
        if(NOT _sym MATCHES "^celt011_")
            string(APPEND _args "--redefine-sym\n${_sym}=celt011_${_sym}\n")
        endif()
    endif()
endforeach()
string(REGEX REPLACE "\n$" "" _args "${_args}")
file(WRITE "${LIB}.redefs" "${_args}")
file(STRINGS "${LIB}.redefs" _redefs)
execute_process(COMMAND "${OBJCOPY}" ${_redefs} "${LIB}" "${LIB}.pref"
    RESULT_VARIABLE _rc)
if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "objcopy failed: ${_rc}")
endif()
file(RENAME "${LIB}.pref" "${LIB}")
