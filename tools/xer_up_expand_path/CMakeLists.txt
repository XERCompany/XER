# xer_up_expand_path — env-var path expander/un-expander used by build
# scripts to sanitize PATH-style lists before they reach busybox/msys
# tools (which would otherwise create literal "%SystemDrive%" dirs).
# Plain Win32 binary, no runtime deps beyond OS DLLs — safe to run at
# any point of the build.
add_executable(xer_up_expand_path xer_up_expand_path.cc)
target_link_libraries(xer_up_expand_path PRIVATE shlwapi)
set_target_properties(xer_up_expand_path PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
if(MSVC)
    target_compile_options(xer_up_expand_path PRIVATE /W4 /WX- /O2)
else()
    target_compile_options(xer_up_expand_path PRIVATE
        -Wall -Wextra -Wpedantic -O3)
endif()
