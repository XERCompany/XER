# Copy the portable XER Studio payload from the runtime output directory.
#
# Required inputs: BIN_DIR, DIST_DIR. The build output already contains the
# statically linked executables, deployed assets, extensions and any optional
# runtime DLLs; the dist directory is a filtered copy of that payload, not a
# second deployment system.
if(NOT BIN_DIR OR NOT DIST_DIR)
    message(FATAL_ERROR "CopyVideoEditorDist: BIN_DIR and DIST_DIR are required")
endif()

if(EXISTS "${DIST_DIR}")
    file(REMOVE_RECURSE "${DIST_DIR}")
endif()
file(MAKE_DIRECTORY "${DIST_DIR}")

set(required_tools
    video_editor.exe
    XERVideoLoader.exe
    XERSyncMedia.exe
    XERFxScript.exe
    VE.ExtensionsRuntime.exe)
foreach(tool IN LISTS required_tools)
    if(NOT EXISTS "${BIN_DIR}/${tool}")
        message(FATAL_ERROR "CopyVideoEditorDist: missing ${BIN_DIR}/${tool}")
    endif()
    file(COPY "${BIN_DIR}/${tool}" DESTINATION "${DIST_DIR}")
endforeach()

# Extension authoring/verification tools ship beside the editor: the runtime
# looks for sibling executables and users can repack .xexrj extensions without
# a development checkout.
foreach(tool IN ITEMS ztzmake.exe ztzvertfy.exe XSJOBuildX.exe)
    if(EXISTS "${BIN_DIR}/${tool}")
        file(COPY "${BIN_DIR}/${tool}" DESTINATION "${DIST_DIR}")
    endif()
endforeach()

if(NOT IS_DIRECTORY "${BIN_DIR}/assets")
    message(FATAL_ERROR "CopyVideoEditorDist: missing ${BIN_DIR}/assets")
endif()
file(COPY "${BIN_DIR}/assets" DESTINATION "${DIST_DIR}")

# Optional dynamically loaded components (CEF/ANGLE/LLVM/etc.) are staged
# beside the executables by their owning targets. Preserve that runtime
# closure without copying unrelated test executables or intermediate files.
file(GLOB runtime_dlls "${BIN_DIR}/*.dll")
foreach(dll IN LISTS runtime_dlls)
    file(COPY "${dll}" DESTINATION "${DIST_DIR}")
endforeach()

message(STATUS "XER Studio dist written to ${DIST_DIR}")
