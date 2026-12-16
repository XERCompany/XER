# CMAKE_USER_MAKE_RULES_OVERRIDE for XerClangCl — loaded after the platform
# modules populate the flag _INIT tables but before they are frozen into
# cache variables. Projects pinning an ancient policy version (x265 calls
# project() before cmake_minimum_required, so CMP0091 is still unset at
# enable_language) bypass both CMAKE_MSVC_RUNTIME_LIBRARY and
# CMAKE_POLICY_DEFAULT_CMP0091 — this pass deletes the /MD(d) CRT selection
# from every per-config default so the toolchain's /MT init flags hold.
foreach(_lang C CXX)
    foreach(_cfg DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
        set(_v "${CMAKE_${_lang}_FLAGS_${_cfg}_INIT}")
        if(_v MATCHES "/M[TD]")
            string(REGEX REPLACE "[ ]*/M[TD]d?" "" _v "${_v}")
            set(CMAKE_${_lang}_FLAGS_${_cfg}_INIT "${_v}")
        endif()
    endforeach()
endforeach()
