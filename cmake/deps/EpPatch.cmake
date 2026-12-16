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
if(DEFINED REPLACE)
    string(REPLACE "${MATCH}" "${REPLACE}" _c "${_c}")
else()
    string(REPLACE "${MATCH}" "${MATCH}\n${AFTER}" _c "${_c}")
endif()
file(WRITE "${FILE}" "${_c}")
