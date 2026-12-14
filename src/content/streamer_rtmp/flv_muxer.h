/**
 * FLV tag muxing for RTMP media messages (FLV specification v10.1 +
 * enhanced-RTMP v2 for HEVC/AV1/VP9 fourcc signaling).
 *
 * RTMP carries audio/video payloads in FLV tag bodies inside type 8/9
 * messages:
 *
 *   video tag: frame type(4) codec id(4) | for H264: avc packet type(1)
 *              + composition time(3) | payload
 *   audio tag: sound format(4) rate(2) size(1) type(1) | for AAC:
 *              aac packet type(1) | payload
 *
 * Enhanced RTMP (Veovera/v2, 2023 — what OBS/YouTube use for HEVC):
 *   video tag byte 0: frame type(4) | 1 | packet type(4) with exttype
 *   bit 0x08 set, followed by fourcc ("hvc1"/"av01"/"vp09").
 */
#pragma once

#include <cstdint>
#include <vector>

namespace XER::Content::StreamerRtmp {

enum class FlvVideoCodec : std::uint8_t {
    kH264 = 7,
    kH265,   // enhanced RTMP fourcc hvc1
    kAv1,    // enhanced RTMP fourcc av01
    kVp9,    // enhanced RTMP fourcc vp09
};

enum class FlvAudioCodec : std::uint8_t {
    kAac = 10,
    kOpus,   // enhanced: sound format 9 usage varies; kept for signaling
    kMp3 = 2,
};

// Video packet kinds for H264: sequence header (avcC) vs NAL units.
enum class AvcPacketType : std::uint8_t {
    kSequenceHeader = 0,
    kNalu = 1,
    kEndOfSequence = 2,
};

// Builds an FLV video tag body for H264.
//   composition_time: signed pts-dts offset in milliseconds.
std::vector<std::uint8_t> BuildAvcVideoTag(const std::vector<std::uint8_t>& nalu,
                                           bool keyframe,
                                           AvcPacketType packet_type,
                                           std::int32_t composition_time);

// Builds an FLV audio tag body for AAC (seq header = AudioSpecificConfig
// or raw frame).
std::vector<std::uint8_t> BuildAacAudioTag(const std::vector<std::uint8_t>& frame,
                                           bool sequence_header);

// Enhanced-RTMP video tag for HEVC/AV1/VP9 (exheader layout).
std::vector<std::uint8_t> BuildEnhancedVideoTag(
    const std::vector<std::uint8_t>& payload, FlvVideoCodec codec,
    bool keyframe, bool sequence_header, std::int32_t composition_time);

}  // namespace XER::Content::StreamerRtmp
