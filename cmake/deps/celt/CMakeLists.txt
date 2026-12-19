cmake_minimum_required(VERSION 3.20)
project(celt VERSION 0.11.4 LANGUAGES C)

file(GLOB CELT_SRCS "${CMAKE_CURRENT_SOURCE_DIR}/libcelt/*.c")
list(FILTER CELT_SRCS EXCLUDE REGEX "testcelt|dump_modes|c64_fft")
# the float build uses the floating-point static modes; the fixed-point
# variant is mutually exclusive upstream.
# static_modes sources are #included by modes.c, never compiled standalone.
list(FILTER CELT_SRCS EXCLUDE REGEX "static_modes")
add_library(celt0 STATIC ${CELT_SRCS})
target_include_directories(celt0 PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/libcelt")
target_compile_definitions(celt0 PRIVATE _CRT_SECURE_NO_WARNINGS)
# opus embeds a forked celt copy with identical symbol names; rename every
# defined global in celt0.lib with a celt011_ prefix so static linking can
# pull both archives. The installed celt.h macro-maps the public API back.
find_program(CELT_NM NAMES llvm-nm REQUIRED)
find_program(CELT_OBJCOPY NAMES llvm-objcopy REQUIRED)
add_custom_command(TARGET celt0 POST_BUILD
    COMMAND "${CMAKE_COMMAND}"
        "-DNM=${CELT_NM}" "-DOBJCOPY=${CELT_OBJCOPY}" "-DLIB=$<TARGET_FILE:celt0>"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/PrefixSymbols.cmake"
    VERBATIM)
install(TARGETS celt0 ARCHIVE DESTINATION lib)
install(FILES libcelt/celt_types.h DESTINATION include/celt)
# celt_header.h is included directly by ffmpeg's decoder wrapper — shim it
# with the same macro mapping.
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/libcelt/celt_header.h" _celt_hdr)
set(_hdr_shim "/* auto-generated: symbol collision shim, see PrefixSymbols.cmake */
")
foreach(_f celt_header_init celt_header_from_packet celt_header_to_packet)
    string(APPEND _hdr_shim "#define ${_f} celt011_${_f}
")
endforeach()
string(APPEND _hdr_shim "
${_celt_hdr}")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/celt_header.h" "${_hdr_shim}")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/celt_header.h" DESTINATION include/celt)
# shim celt.h: macro-map the public API onto the prefixed symbols, then pull
# in the upstream declarations verbatim.
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/libcelt/celt.h" _celt_h)
set(_celt_api celt_check_int celt_check_int_ptr celt_check_mode_ptr_ptr
    celt_decode celt_decode_float celt_decoder_create celt_decoder_create_custom
    celt_decoder_ctl celt_decoder_destroy celt_decoder_get_size
    celt_decoder_get_size_custom celt_decoder_init celt_decoder_init_custom
    celt_encode celt_encode_float celt_encoder_create celt_encoder_create_custom
    celt_encoder_ctl celt_encoder_destroy celt_encoder_get_size
    celt_encoder_get_size_custom celt_encoder_init celt_encoder_init_custom
    celt_mode_create celt_mode_destroy celt_strerror
    celt_header_init celt_header_from_packet celt_header_to_packet)
set(_shim "/* auto-generated: symbol collision shim, see PrefixSymbols.cmake */
")
foreach(_f IN LISTS _celt_api)
    string(APPEND _shim "#define ${_f} celt011_${_f}
")
endforeach()
string(APPEND _shim "
${_celt_h}")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/celt.h" "${_shim}")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/celt.h" DESTINATION include/celt)

file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/celt.pc.in"
"prefix=@CMAKE_INSTALL_PREFIX@
exec_prefix=\${prefix}
libdir=\${exec_prefix}/lib
includedir=\${prefix}/include

Name: celt
Description: CELT ultra-low delay audio codec
Version: @PROJECT_VERSION@
Libs: -L\${libdir} -lcelt0
Libs.private: -lm
Cflags: -I\${includedir}
")
configure_file("${CMAKE_CURRENT_BINARY_DIR}/celt.pc.in" "${CMAKE_CURRENT_BINARY_DIR}/celt.pc" @ONLY)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/celt.pc" DESTINATION lib/pkgconfig)
