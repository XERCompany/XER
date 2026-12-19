# In-place literal text edit of FILE, used as a PATCH_COMMAND where platform
# sed cannot emit newlines.
#   replace:  -DFILE=<path> -DMATCH=<text> -DREPLACE=<text>
#   insert:   -DFILE=<path> -DMATCH=<text> -DAFTER=<text>  (AFTER goes on the next line)
# MATCH/REPLACE/AFTER may instead be given as *_FILE=<path> whose content is
# used verbatim — for strings containing '$', which cannot survive the
# ninja command-line escaping.
foreach(v MATCH REPLACE AFTER)
    if(DEFINED ${v}_FILE)
        file(READ "${${v}_FILE}" ${v})
    endif()
endforeach()
file(READ "${FILE}" _c)
# idempotent: EP patch steps re-run whenever the recipe changes, so an insert
# or replacement that already landed must be a no-op.
if(DEFINED REPLACE)
    # replace is naturally idempotent once MATCH disappears — except when the
    # replacement embeds the match itself (e.g. adding branches around an
    # include line); guard that case by the payload's presence.
    string(FIND "${REPLACE}" "${MATCH}" _embeds)
    set(_skip FALSE)
    if(NOT _embeds EQUAL -1)
        string(FIND "${_c}" "${REPLACE}" _already)
        if(NOT _already EQUAL -1)
            set(_skip TRUE)
        endif()
    endif()
    if(NOT _skip)
        string(REPLACE "${MATCH}" "${REPLACE}" _c "${_c}")
    endif()
else()
    string(FIND "${_c}" "${AFTER}" _already)
    if(_already EQUAL -1)
        string(REPLACE "${MATCH}" "${MATCH}\n${AFTER}" _c "${_c}")
    endif()
endif()
file(WRITE "${FILE}" "${_c}")
