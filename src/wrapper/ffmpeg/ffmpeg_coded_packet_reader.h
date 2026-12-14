/**
 * CodedPacketReader — coded (compressed) packet access for remuxing
 * pipelines. Unlike the decoder-facing bridge APIs, this reads packets
 * WITHOUT decoding: payload bits pass through untouched, as RTMP/HLS
 * muxers need (`ffmpeg -c copy` semantics).
 *
 * Part of the FFmpeg wrapper: all libav* usage stays confined to
 * src/wrapper/ffmpeg — consumers use this header only.
 */
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace XER::Bridge::FFmpeg {

struct CodedStreamConfig {
    // Video (FLV-compatible ids where applicable: 7 = H264/HEVC-in-avcC
    // style; enhanced ids 12/13 for AV1/VP9).
    int video_codec = 0;
    bool video_is_h265 = false;
    int width = 0;
    int height = 0;
    double fps = 0;
    std::vector<std::uint8_t> video_extradata;  // avcC / hvcC

    // Audio (10 = AAC, 2 = MP3).
    int audio_codec = 0;
    int sample_rate = 0;
    int channels = 0;
    std::vector<std::uint8_t> audio_extradata;  // AudioSpecificConfig

    double duration_seconds = 0;
};

struct CodedPacket {
    enum class Type : std::uint8_t { kVideo, kAudio, kOther };
    Type type = Type::kOther;
    bool keyframe = false;
    std::int64_t pts_ms = 0;
    std::int64_t dts_ms = 0;
    std::vector<std::uint8_t> payload;
};

class CodedPacketReader {
public:
    CodedPacketReader();
    ~CodedPacketReader();

    bool Open(const std::string& path, std::string* error);
    void Close();
    bool IsOpen() const;

    const CodedStreamConfig& config() const { return config_; }

    // Reads the next packet in interleaved container order. Returns
    // false at EOF or on error (error set in the error case only).
    bool ReadNext(CodedPacket* packet, std::string* error);

private:
    struct Impl;
    Impl* impl_;
    CodedStreamConfig config_;
};

}  // namespace XER::Bridge::FFmpeg
