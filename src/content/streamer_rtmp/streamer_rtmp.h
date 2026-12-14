/**
 * XER::Content::StreamerRtmp — RTMP live streaming from media files.
 *
 * Umbrella API header for the module. Layer map:
 *
 *   amf0.h               AMF0 codec (command messages)
 *   rtmp_chunk.h         handshake + chunk stream protocol (spec 5-7)
 *   flv_muxer.h          FLV tag bodies for H264/H265/AAC (+ enhanced
 *                        RTMP exheader for HEVC/AV1/VP9)
 *   rtmp_session.h       connect/createStream/publish session logic
 *                        over an injected byte transport
 *   rtmp_transport.h     production transport: project sockets
 *                        (src/content/network/socket)
 *   coded_packet_source.h  libavformat remux reader (no transcode)
 *   media_streamer.h     the end-to-end file→RTMP pipeline
 *
 * Usage:
 *   using namespace XER::Content::StreamerRtmp;
 *   RtmpSocketTransport transport;
 *   std::string error;
 *   if (!transport.Connect("ingest.example.com", 1935, &error)) ...
 *   MediaFileStreamer streamer;
 *   streamer.StreamFile("movie.mp4",
 *                       ParseRtmpUrl("rtmp://ingest.example.com/live/key"),
 *                       &transport, &error);
 */
#pragma once

#include "content/streamer_rtmp/amf0.h"
#include "content/streamer_rtmp/coded_packet_source.h"
#include "content/streamer_rtmp/flv_muxer.h"
#include "content/streamer_rtmp/media_streamer.h"
#include "content/streamer_rtmp/rtmp_chunk.h"
#include "content/streamer_rtmp/rtmp_session.h"
#include "content/streamer_rtmp/rtmp_transport.h"
