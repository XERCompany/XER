/**
 * CodedPacketSource — streamer-side alias of the FFmpeg wrapper's
 * coded packet API (src/wrapper/ffmpeg/ffmpeg_coded_packet_reader.h).
 * All libav* usage stays confined to the wrapper per the project's
 * architecture rule; streamer_rtmp consumes the project API.
 */
#pragma once

#include "wrapper/ffmpeg/ffmpeg_coded_packet_reader.h"

namespace XER::Content::StreamerRtmp {

using CodedPacket = XER::Bridge::FFmpeg::CodedPacket;
using StreamConfig = XER::Bridge::FFmpeg::CodedStreamConfig;
using CodedPacketSource = XER::Bridge::FFmpeg::CodedPacketReader;

}  // namespace XER::Content::StreamerRtmp
