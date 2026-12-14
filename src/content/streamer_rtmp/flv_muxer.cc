#include "content/streamer_rtmp/flv_muxer.h"

namespace XER::Content::StreamerRtmp {

namespace {

void AppendU24BE(std::uint32_t v, std::vector<std::uint8_t>* out) {
    out->push_back(static_cast<std::uint8_t>(v >> 16));
    out->push_back(static_cast<std::uint8_t>(v >> 8));
    out->push_back(static_cast<std::uint8_t>(v));
}

const char* FourccFor(FlvVideoCodec codec) {
    switch (codec) {
        case FlvVideoCodec::kH265: return "hvc1";
        case FlvVideoCodec::kAv1: return "av01";
        case FlvVideoCodec::kVp9: return "vp09";
        default: return "avc1";
    }
}

}  // namespace

std::vector<std::uint8_t> BuildAvcVideoTag(const std::vector<std::uint8_t>& nalu,
                                           bool keyframe,
                                           AvcPacketType packet_type,
                                           std::int32_t composition_time) {
    std::vector<std::uint8_t> out;
    // frame type (1=keyframe/2=inter) << 4 | codec id 7 (AVC).
    out.push_back(static_cast<std::uint8_t>((keyframe ? 1 : 2) << 4 | 7));
    out.push_back(static_cast<std::uint8_t>(packet_type));
    // Composition time is a signed 24-bit value.
    AppendU24BE(static_cast<std::uint32_t>(composition_time) & 0xFFFFFF,
                &out);
    out.insert(out.end(), nalu.begin(), nalu.end());
    return out;
}

std::vector<std::uint8_t> BuildAacAudioTag(
    const std::vector<std::uint8_t>& frame, bool sequence_header) {
    std::vector<std::uint8_t> out;
    // sound format 10 (AAC) | rate 3 (44kHz) | size 1 (16bit) | type 1
    // (stereo) — FLV stores the high bits; actual channels/rate live in
    // the AudioSpecificConfig.
    out.push_back(static_cast<std::uint8_t>((10 << 4) | (3 << 2) |
                                            (1 << 1) | 1));
    out.push_back(sequence_header ? 0 : 1);  // AAC packet type
    out.insert(out.end(), frame.begin(), frame.end());
    return out;
}

std::vector<std::uint8_t> BuildEnhancedVideoTag(
    const std::vector<std::uint8_t>& payload, FlvVideoCodec codec,
    bool keyframe, bool sequence_header, std::int32_t composition_time) {
    // Enhanced-RTMP exheader (Veovera spec v1): byte0 = frame type(3
    // bits in high nibble after the leading 1) — layout: 1 | frame
    // type(3) | packet type(4).
    std::vector<std::uint8_t> out;
    const std::uint8_t frame_type = keyframe ? 1 : 2;
    const std::uint8_t packet_type =
        sequence_header ? 0 : 1;  // 0 seq start, 1 coded frames
    out.push_back(static_cast<std::uint8_t>(0x80 | (frame_type << 4) |
                                            packet_type));
    const char* fcc = FourccFor(codec);
    out.insert(out.end(), fcc, fcc + 4);
    if (!sequence_header)
        AppendU24BE(static_cast<std::uint32_t>(composition_time) & 0xFFFFFF,
                    &out);
    out.insert(out.end(), payload.begin(), payload.end());
    return out;
}

}  // namespace XER::Content::StreamerRtmp
