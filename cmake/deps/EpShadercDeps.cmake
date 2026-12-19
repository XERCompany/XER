# EpShadercDeps.cmake — populate shaderc's third_party with the DEPS-pinned
# revisions (v2026.5). shaderc's cmake only wires glslang/spirv when they sit
# in third_party as source trees.
#   cmake -DSRC=<shaderc checkout> -P EpShadercDeps.cmake
if(NOT SRC)
    message(FATAL_ERROR "EpShadercDeps: SRC required")
endif()
foreach(spec IN ITEMS
        "glslang|d1af4663be4afac702c852479b233a93272165b9|https://github.com/KhronosGroup/glslang.git"
        "spirv-tools|bae21b0eccf2959ae63addd37723403a30eb1070|https://github.com/KhronosGroup/SPIRV-Tools.git"
        "spirv-headers|fb1379425b16e58dcbdda7be0f8604a7f5cdce78|https://github.com/KhronosGroup/SPIRV-Headers.git")
    string(REPLACE "|" ";" _p "${spec}")
    list(GET _p 0 _name)
    list(GET _p 1 _rev)
    list(GET _p 2 _url)
    set(_dir "${SRC}/third_party/${_name}")
    if(NOT IS_DIRECTORY "${_dir}/.git")
        file(REMOVE_RECURSE "${_dir}")
        execute_process(COMMAND git clone --quiet "${_url}" "${_dir}"
            RESULT_VARIABLE _rc)
        if(NOT _rc EQUAL 0)
            message(FATAL_ERROR "EpShadercDeps: clone ${_name} failed")
        endif()
    endif()
    execute_process(COMMAND git checkout --quiet "${_rev}"
        WORKING_DIRECTORY "${_dir}" RESULT_VARIABLE _rc)
    if(NOT _rc EQUAL 0)
        message(FATAL_ERROR "EpShadercDeps: checkout ${_name} ${_rev} failed")
    endif()
endforeach()
message(STATUS "EpShadercDeps: third_party populated")
