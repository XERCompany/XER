# xer_strip_dead_llvm_link_paths()
#
# The official LLVM Windows release exports CMake targets whose
# INTERFACE_LINK_LIBRARIES bake in absolute paths from the machine that
# built them — most visibly the DIA SDK's diaguids.lib under the LLVM
# build worker's Visual Studio install (LLVMDebugInfoPDB). That path
# does not exist here ("missing and no known rule to make it" at ninja
# time). The DIA-backed PDB reader is only used by llvm-pdbutil-style
# tools; nothing in the Orc JIT / clangTooling closures references the
# DIA objects, so dropping the dead paths is sufficient and correct.
function(xer_strip_dead_llvm_link_paths)
    set(_xer_candidates "")
    if(DEFINED LLVM_AVAILABLE_LIBS)
        list(APPEND _xer_candidates ${LLVM_AVAILABLE_LIBS})
    endif()
    if(DEFINED LLVM_EXPORTED_TARGETS)
        list(APPEND _xer_candidates ${LLVM_EXPORTED_TARGETS})
    endif()
    if(DEFINED CLANG_EXPORTED_TARGETS)
        list(APPEND _xer_candidates ${CLANG_EXPORTED_TARGETS})
    endif()
    list(REMOVE_DUPLICATES _xer_candidates)
    foreach(_xer_llvmtgt IN LISTS _xer_candidates)
        if(NOT TARGET ${_xer_llvmtgt})
            continue()
        endif()
        get_target_property(_xer_libs ${_xer_llvmtgt} INTERFACE_LINK_LIBRARIES)
        if(NOT _xer_libs)
            continue()
        endif()
        set(_xer_kept "")
        foreach(_xer_lib IN LISTS _xer_libs)
            # Entries may be plain absolute paths or wrapped in
            # $<LINK_ONLY:...>; probe the inner path either way.
            set(_xer_probe "${_xer_lib}")
            if(_xer_probe MATCHES "^\\$<LINK_ONLY:(.+)>$")
                set(_xer_probe "${CMAKE_MATCH_1}")
            endif()
            if((IS_ABSOLUTE "${_xer_probe}" OR _xer_probe MATCHES "^[A-Za-z]:/") AND NOT EXISTS "${_xer_probe}")
                continue()
            endif()
            list(APPEND _xer_kept "${_xer_lib}")
        endforeach()
        if(NOT "${_xer_kept}" STREQUAL "${_xer_libs}")
            set_target_properties(${_xer_llvmtgt} PROPERTIES
                INTERFACE_LINK_LIBRARIES "${_xer_kept}")
        endif()
    endforeach()
endfunction()
