# Static archives in the prefix are named after their cmake targets, but the
# generated pkg-config metadata of dependents (leptonica chain) references
# classic unix names. Provide the classic names as copies so that consumers
# linking through those .pc files resolve every archive. m.lib is the
# traditional empty math shim — the CRT already carries libm symbols.
if(NOT DEFINED PREFIX_DIR)
    message(FATAL_ERROR "PREFIX_DIR required")
endif()
if(NOT DEFINED LLVM_AR)
    set(LLVM_AR llvm-ar)
endif()
foreach(pair IN ITEMS "libjpeg.lib|jpeg.lib" "z.lib|zlibstatic.lib" "libvpx.a|vpx.lib" "libopenmpt.a|openmpt.lib" "xevd/xevd.lib|xevd.lib" "xeve/xeve.lib|xeve.lib")
    string(REPLACE "|" ";" parts "${pair}")
    list(GET parts 0 src)
    list(GET parts 1 dst)
    if(EXISTS "${PREFIX_DIR}/lib/${src}")
        file(COPY_FILE "${PREFIX_DIR}/lib/${src}" "${PREFIX_DIR}/lib/${dst}" ONLY_IF_DIFFERENT)
    endif()
endforeach()
if(NOT EXISTS "${PREFIX_DIR}/lib/m.lib")
    execute_process(COMMAND "${LLVM_AR}" crs "${PREFIX_DIR}/lib/m.lib")
endif()
