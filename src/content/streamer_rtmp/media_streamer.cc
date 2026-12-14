#include "content/streamer_rtmp/media_streamer.h"

#include <chrono>
#include <thread>

#include "content/streamer_rtmp/flv_muxer.h"

namespace XER::Content::StreamerRtmp {

MediaFileStreamer::MediaFileStreamer(Options options)
    : options_(std::move(options)) {
    if (!options_.sleep_ms) {
        options_.sleep_ms = [](int ms) {
            if (ms > 0)
                std::this_thread::sleep_for(std::chrono::milliseconds(ms));
        };
    }
}

bool MediaFileStreamer::SendSequenceHeaders(const StreamConfig& config,
                                            std::string* error) {
    if (!config.video_extradata.empty() && config.video_codec == 7) {
        RtmpMessage msg;
        msg.type = static_cast<std::uint8_t>(RtmpMessageType::kVideo);
        msg.chunk_stream_id = 6;
        msg.timestamp = 0;
        // HEVC uses the enhanced-RTMP exheader sequence start (hvcC);
        // H264 uses the legacy avcC sequence header.
        if (config.video_is_h265)
            msg.payload = BuildEnhancedVideoTag(config.video_extradata,
                                                FlvVideoCodec::kH265, true,
                                                true, 0);
        else
            msg.payload = BuildAvcVideoTag(config.video_extradata, true,
                                           AvcPacketType::kSequenceHeader, 0);
        if (!session_->SendMedia(msg, error)) return false;
    }
    if (!config.audio_extradata.empty() && config.audio_codec == 10) {
        RtmpMessage msg;
        msg.type = static_cast<std::uint8_t>(RtmpMessageType::kAudio);
        msg.chunk_stream_id = 5;
        msg.timestamp = 0;
        msg.payload = BuildAacAudioTag(config.audio_extradata, true);
        if (!session_->SendMedia(msg, error)) return false;
    }
    return true;
}

bool MediaFileStreamer::StreamFile(const std::string& file_path,
                                   const RtmpUrl& url,
                                   RtmpTransport* transport,
                                   std::string* error) {
    stats_ = StreamerStats{};

    CodedPacketSource source;
    if (!source.Open(file_path, error)) return false;

    session_ = std::make_unique<RtmpSession>(transport);
    const auto& config = source.config();
    session_->SetCodecs(config.video_codec, config.audio_codec);
    session_->SetMediaInfo(config.duration_seconds, config.sample_rate,
                           config.channels);
    if (!session_->ConnectPublish(url, error)) return false;
    if (!session_->SendMetadata(config.width, config.height, config.fps,
                                error))
        return false;
    if (!SendSequenceHeaders(config, error)) return false;

    const auto start = std::chrono::steady_clock::now();
    // Timestamp epoch normalization: mp4 edit lists often produce
    // negative initial dts, and RTMP timestamps are unsigned ms since
    // stream start — the first packet's dts becomes the zero point.
    // Across loops the timeline continues: loop_epoch advances by the
    // file duration each restart so timestamps never go backwards.
    std::int64_t epoch_ms = 0;
    bool epoch_set = false;
    std::int64_t loop_epoch = 0;
    int loops_done = 0;
    CodedPacket packet;
    while (true) {
        if (!source.ReadNext(&packet, error)) {
            if (error && !error->empty()) return false;
            // EOF: loop when configured.
            if (options_.loop_count == 0 ||
                (options_.loop_count > 0 && loops_done >= options_.loop_count))
                break;
            if (!source.Open(file_path, error)) return false;
            ++loops_done;
            loop_epoch += static_cast<std::int64_t>(
                source.config().duration_seconds * 1000.0) + 100;
            epoch_set = false;
            continue;
        }
        if (!epoch_set) {
            epoch_ms = packet.dts_ms - loop_epoch;
            epoch_set = true;
        }
        if (packet.type == CodedPacket::Type::kOther) continue;
        if (!epoch_set) {
            epoch_ms = packet.dts_ms;
            epoch_set = true;
        }
        packet.pts_ms -= epoch_ms;
        packet.dts_ms -= epoch_ms;
        if (packet.pts_ms < 0) packet.pts_ms = 0;
        if (packet.dts_ms < 0) packet.dts_ms = 0;

        // Real-time pacing: hold the output timeline to the file's dts.
        if (options_.realtime) {
            const auto now = std::chrono::steady_clock::now();
            const double elapsed_ms =
                std::chrono::duration<double, std::milli>(now - start)
                    .count();
            const double wait = packet.dts_ms - elapsed_ms;
            if (wait > 1) options_.sleep_ms(static_cast<int>(wait));
        }

        RtmpMessage msg;
        if (packet.type == CodedPacket::Type::kVideo) {
            msg.type = static_cast<std::uint8_t>(RtmpMessageType::kVideo);
            msg.chunk_stream_id = 6;
            msg.timestamp = static_cast<std::uint32_t>(packet.dts_ms);
            const std::int32_t cts = static_cast<std::int32_t>(
                packet.pts_ms - packet.dts_ms);
            if (config.video_is_h265) {
                msg.payload = BuildEnhancedVideoTag(
                    packet.payload, FlvVideoCodec::kH265, packet.keyframe,
                    false, cts);
            } else {
                msg.payload = BuildAvcVideoTag(packet.payload,
                                               packet.keyframe,
                                               AvcPacketType::kNalu, cts);
            }
            ++stats_.video_packets;
        } else {
            msg.type = static_cast<std::uint8_t>(RtmpMessageType::kAudio);
            msg.chunk_stream_id = 5;
            msg.timestamp = static_cast<std::uint32_t>(packet.pts_ms);
            if (config.audio_codec == 10)
                msg.payload = BuildAacAudioTag(packet.payload, false);
            else {
                // Non-AAC audio passes through with the generic header
                // byte for its format (mp3 etc).
                std::vector<std::uint8_t> body;
                body.push_back(static_cast<std::uint8_t>(
                    (config.audio_codec & 0xf) << 4 | 0x0f));
                body.insert(body.end(), packet.payload.begin(),
                            packet.payload.end());
                msg.payload = std::move(body);
            }
            ++stats_.audio_packets;
        }
        stats_.last_pts_ms = static_cast<double>(packet.pts_ms);

        const std::size_t before = msg.payload.size();
        if (!session_->SendMedia(msg, error)) return false;
        stats_.bytes_sent += before;
    }
    return true;
}

}  // namespace XER::Content::StreamerRtmp
