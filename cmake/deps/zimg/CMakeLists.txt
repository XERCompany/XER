cmake_minimum_required(VERSION 3.20)
project(zimg VERSION 3.0.5 LANGUAGES C CXX)

file(GLOB_RECURSE ZIMG_ALL "${CMAKE_CURRENT_SOURCE_DIR}/src/zimg/*.cpp")
# arm neon paths are inapplicable on x86_64 windows; x86 simd files carry
# per-file isa flags mirroring the upstream autotools layout.
list(FILTER ZIMG_ALL EXCLUDE REGEX "/arm/")
add_library(zimg STATIC ${ZIMG_ALL})
target_include_directories(zimg PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src/zimg")
target_compile_definitions(zimg PRIVATE ZIMG_X86)
target_compile_features(zimg PRIVATE cxx_std_14)

set(AVX512_BASE -mavx512f -mavx512cd -mavx512vl -mavx512bw -mavx512dq)
foreach(src IN LISTS ZIMG_ALL)
    get_filename_component(fname "${src}" NAME)
    if(fname MATCHES "vnni")
        set_source_files_properties("${src}" PROPERTIES COMPILE_OPTIONS "-mavx512f;-mavx512cd;-mavx512vl;-mavx512bw;-mavx512dq;-mavx512vnni")
    elseif(fname MATCHES "avx512")
        set_source_files_properties("${src}" PROPERTIES COMPILE_OPTIONS "-mavx512f;-mavx512cd;-mavx512vl;-mavx512bw;-mavx512dq")
    elseif(fname MATCHES "avx2")
        set_source_files_properties("${src}" PROPERTIES COMPILE_OPTIONS "-mavx2;-mfma;-mf16c")
    elseif(fname MATCHES "avx")
        set_source_files_properties("${src}" PROPERTIES COMPILE_OPTIONS "-mavx")
    elseif(fname MATCHES "f16c")
        set_source_files_properties("${src}" PROPERTIES COMPILE_OPTIONS "-mf16c")
    endif()
endforeach()

install(TARGETS zimg ARCHIVE DESTINATION lib)
install(FILES src/zimg/api/zimg.h src/zimg/api/zimg++.hpp DESTINATION include)

file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/zimg.pc.in"
"prefix=@CMAKE_INSTALL_PREFIX@
exec_prefix=\${prefix}
libdir=\${exec_prefix}/lib
includedir=\${prefix}/include

Name: zimg
Description: Scaling, colorspace and depth conversion library
Version: @PROJECT_VERSION@
Libs: -L\${libdir} -lzimg
Cflags: -I\${includedir}
")
configure_file("${CMAKE_CURRENT_BINARY_DIR}/zimg.pc.in" "${CMAKE_CURRENT_BINARY_DIR}/zimg.pc" @ONLY)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/zimg.pc" DESTINATION lib/pkgconfig)
