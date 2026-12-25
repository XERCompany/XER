# cef install phase: expose the freshly built minimal distrib through the
# shared prefix. Two consumption views of the same artifacts:
#   include/chromium/          user-facing include root — every cef header
#                              plus the wrapper C++ sources (compiled inside
#                              XER with /MT; the distrib's own objects are /MD)
#   opt/cef/                   full distro layout (cmake/, include/, Release/,
#                              Resources/, libcef_dll/) — FindCEF's machinery
#                              consumes this root unchanged, same contract as
#                              the old third_party/cef manual provision
#   lib/cmake/cef/cef-version.cmake   pin provenance
#
# Expected -D vars: CHROMIUM_WORK, PREFIX, CEF_COMMIT, CEF_BRANCH

file(GLOB distribs "${CHROMIUM_WORK}/chromium/src/cef/binary_distrib/cef_binary_*_windows64_minimal")
if(NOT distribs)
    message(FATAL_ERROR "no cef binary_distrib found under ${CHROMIUM_WORK} — build phase incomplete")
endif()
list(GET distribs 0 distrib)
message(STATUS "[cef] installing from ${distrib}")

# User-facing include root.
file(REMOVE_RECURSE "${PREFIX}/include/chromium")
file(COPY "${distrib}/include/" DESTINATION "${PREFIX}/include/chromium")
file(COPY "${distrib}/libcef_dll/" DESTINATION "${PREFIX}/include/chromium/libcef_dll")

# Full distro root for the FindCEF machinery.
set(cef_root "${PREFIX}/opt/cef")
file(REMOVE_RECURSE "${cef_root}")
file(COPY "${distrib}/" DESTINATION "${cef_root}")

# Import library also visible on the conventional lib path.
file(MAKE_DIRECTORY "${PREFIX}/lib")
file(COPY "${distrib}/Release/libcef.lib" DESTINATION "${PREFIX}/lib")

file(MAKE_DIRECTORY "${PREFIX}/lib/cmake/cef")
file(WRITE "${PREFIX}/lib/cmake/cef/cef-version.cmake"
    "set(CEF_COMMIT ${CEF_COMMIT})\nset(CEF_BRANCH ${CEF_BRANCH})\n")
message(STATUS "[cef] installed: include/chromium + opt/cef distro root")
