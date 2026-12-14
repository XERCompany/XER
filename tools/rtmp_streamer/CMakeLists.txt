# tools/rtmp_streamer — xer_rtmp_streamer.exe CLI: file -> RTMP publish.

add_executable(xer_rtmp_streamer rtmp_streamer.cc)

target_include_directories(xer_rtmp_streamer PRIVATE
    ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(xer_rtmp_streamer PRIVATE
    XER_ContentStreamerRtmp
)

target_compile_features(xer_rtmp_streamer PRIVATE cxx_std_23)
