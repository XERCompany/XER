# xer_strip_dead_llvm_link_paths()
#
# The official LLVM Windows release exports CMake targets whose
# INTERFACE_LINK_LIBRARIES bake in absolute paths from the machine that
# built them — most visibly the DIA SDK's diaguids.lib under the LLVM
# build worker's Visual Studio install. That path does not exist here
# ("missing and no known rule to make it" at ninja time). The DIA-backed
# PDB reader is only used by llvm-pdbutil-style tools; nothing in the
# Orc JIT / clangTooling closures references the DIA objects, so dropping
# the dead paths is sufficient and correct.
function(xer_strip_dead_llvm_link_paths)
    if(NOT DEFINED LLVM_EXPORTED_TARGETS)
        return()
    endif()
    foreach(_xer_llvmtgt IN LISTS LLVM_EXPORTED_TARGETS)
        if(NOT TARGET ${_xer_llvmtgt})
            continue()
        endif()
        get_target_property(_xer_libs ${_xer_llvmtgt} INTERFACE_LINK_LIBRARIES)
        if(NOT _xer_libs)
            continue()
        endif()
        set(_xer_kept "")
        foreach(_xer_lib IN LISTS _xer_libs)
            if(IS_ABSOLUTE "${_xer_lib}" AND NOT EXISTS "${_xer_lib}")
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
