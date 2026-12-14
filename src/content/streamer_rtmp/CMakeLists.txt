# XER Content: RTMP live streaming (file -> RTMP publish).
#
# Layer map: AMF0 codec, chunk-stream protocol (handshake/chunking),
# FLV tag muxing, publish session logic over an injected transport,
# production transport over project sockets (content/network/socket),
# coded-packet remuxing through the FFmpeg wrapper API — per the
# project rule all libav* usage stays inside src/wrapper/ffmpeg.

file(GLOB STREAMER_RTMP_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/*.cc")
file(GLOB STREAMER_RTMP_HEADERS "${CMAKE_CURRENT_SOURCE_DIR}/*.h")

add_library(XER_ContentStreamerRtmp STATIC
    ${STREAMER_RTMP_SOURCES} ${STREAMER_RTMP_HEADERS})

target_include_directories(XER_ContentStreamerRtmp
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/../..
)

# Project API linkage: FFmpeg wrapper (coded packet reader — carries
# the ENGINE_HAS_FFMPEG_BRIDGE interface definitions) and the network
# socket layer for the production transport.
target_link_libraries(XER_ContentStreamerRtmp
    PUBLIC
        XER_FFmpeg
        XER_Network
)

target_compile_features(XER_ContentStreamerRtmp PUBLIC cxx_std_23)

if(MSVC)
    target_compile_options(XER_ContentStreamerRtmp PRIVATE /W4 /WX- /O2)
else()
    target_compile_options(XER_ContentStreamerRtmp PRIVATE -Wall -Wextra -Wpedantic -O3)
endif()
