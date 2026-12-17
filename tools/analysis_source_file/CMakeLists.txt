# analysis_source_file — clang C++ API (libtooling/AST) source analyzer.
# Requires clang dev headers/libs. Preferred source is the provisioned
# toolchain prefix third_party/toolchains/llvm-project (static
# clang*.lib + LLVM*.lib and their CMake package configs); other
# layouts fall back to shared libclang-cpp / libLLVM. When the dev
# package is absent the tool is skipped entirely instead of breaking
# the build.

# Resolve the toolchain llvm-project first so ClangConfig.cmake lands
# on ours, not on whatever LLVM happens to be on PATH.
if(DEFINED XER_TOOLCHAINS AND
   EXISTS "${XER_TOOLCHAINS}/llvm-project/lib/cmake/clang/ClangConfig.cmake")
    set(LLVM_DIR "${XER_TOOLCHAINS}/llvm-project/lib/cmake/llvm"
        CACHE PATH "LLVM package dir (toolchain)" FORCE)
    set(Clang_DIR "${XER_TOOLCHAINS}/llvm-project/lib/cmake/clang"
        CACHE PATH "Clang package dir (toolchain)" FORCE)
endif()
find_package(Clang CONFIG QUIET)
if(Clang_FOUND)
    include(${PROJECT_SOURCE_DIR}/cmake/XerLlvmSanitize.cmake)
    xer_strip_dead_llvm_link_paths()
endif()
set(_asf_have_clang FALSE)
if(Clang_FOUND)
    get_filename_component(_asf_probe "${Clang_DIR}/../../.." REALPATH)
    if(EXISTS "${_asf_probe}/include/clang/AST/AST.h")
        set(_asf_have_clang TRUE)
    endif()
endif()
if(NOT _asf_have_clang)
    message(STATUS "analysis_source_file: clang dev package not available — skipping tool")
else()
add_executable(analysis_source_file
    analysis_source_file.cc
    options.cc
    file_scanner.cc
    ast_analysis.cc
    json_report.cc
    code_emit.cc)
target_compile_features(analysis_source_file PRIVATE cxx_std_17)

find_package(jsoncpp CONFIG QUIET)
if(NOT TARGET JsonCpp::JsonCpp AND NOT TARGET jsoncpp_static)
    find_package(jsoncpp QUIET)
endif()
if(TARGET JsonCpp::JsonCpp)
    target_link_libraries(analysis_source_file PRIVATE JsonCpp::JsonCpp)
elseif(TARGET jsoncpp_static)
    target_link_libraries(analysis_source_file PRIVATE jsoncpp_static)
else()
    find_library(XER_JSONCPP_LIB NAMES jsoncpp)
    target_link_libraries(analysis_source_file PRIVATE ${XER_JSONCPP_LIB})
endif()

if(TARGET clangTooling)
    # Static clang libraries from the toolchain prefix — the exported
    # Clang/LLVM CMake targets carry the full transitive closure.
    get_filename_component(_asf_prefix "${Clang_DIR}/../../.." REALPATH)
    target_include_directories(analysis_source_file SYSTEM PRIVATE
        "${_asf_prefix}/include")
    target_link_libraries(analysis_source_file PRIVATE
        clangTooling clangFrontend clangParse clangSema clangAST
        clangLex clangBasic clangDriver clangSerialization clangSupport)
elseif(WIN32)
    # MSYS2 clang64 ships shared libclang-cpp; LLVM/Clang CMake packages
    # point at the toolchain prefix.
    if(Clang_FOUND)
        get_filename_component(_asf_prefix "${Clang_DIR}/../../.." REALPATH)
        target_include_directories(analysis_source_file PRIVATE "${_asf_prefix}/include")
        target_link_directories(analysis_source_file PRIVATE "${_asf_prefix}/lib")
    endif()
    target_link_libraries(analysis_source_file PRIVATE clang-cpp libLLVM)
else()
    # Linux: llvm-N toolchain (apt llvm-14-dev libclang-14-dev). The
    # libclang-cpp shared object carries the whole C++ API surface.
    find_program(XER_LLVM_CONFIG NAMES llvm-config llvm-config-18 llvm-config-17 llvm-config-16 llvm-config-15 llvm-config-14)
    if(XER_LLVM_CONFIG)
        execute_process(COMMAND ${XER_LLVM_CONFIG} --includedir OUTPUT_VARIABLE _asf_inc OUTPUT_STRIP_TRAILING_WHITESPACE)
        execute_process(COMMAND ${XER_LLVM_CONFIG} --libdir OUTPUT_VARIABLE _asf_libdir OUTPUT_STRIP_TRAILING_WHITESPACE)
        execute_process(COMMAND ${XER_LLVM_CONFIG} --libs core OUTPUT_VARIABLE _asf_llvmlibs OUTPUT_STRIP_TRAILING_WHITESPACE)
        execute_process(COMMAND ${XER_LLVM_CONFIG} --system-libs OUTPUT_VARIABLE _asf_syslibs OUTPUT_STRIP_TRAILING_WHITESPACE)
        target_include_directories(analysis_source_file PRIVATE "${_asf_inc}")
        separate_arguments(_asf_llvmlibs)
        separate_arguments(_asf_syslibs)
    endif()
    find_library(XER_CLANGCPP_SO NAMES clang-cpp libclang-cpp.so.18 libclang-cpp.so.17 libclang-cpp.so.16 libclang-cpp.so.15 libclang-cpp.so.14
        PATHS ${_asf_libdir} /usr/lib/x86_64-linux-gnu)
    if(XER_CLANGCPP_SO)
        target_link_libraries(analysis_source_file PRIVATE ${XER_CLANGCPP_SO} ${_asf_llvmlibs} ${_asf_syslibs})
    else()
        message(WARNING "analysis_source_file: libclang-cpp not found — target will not link")
    endif()
endif()

set_target_properties(analysis_source_file PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
endif()
