/**
 * MediaFileStreamer — the clean file→RTMP path (task spec: "самая
 * четкая стрим из медиа файла с использованием API проекта").
 *
 * Pipeline, all project APIs:
 *   file ── CodedPacketSource (libavformat remux, no transcode)
 *        ── FLV tag muxing (flv_muxer)
 *        ── RtmpSession (rtmp_session) over project sockets
 *           (src/content/network/socket)
 *
 * Sequence headers (avcC / AudioSpecificConfig) go first, then packets
 * stream in dts order with optional real-time pacing.
 */
#pragma once

#include <functional>
#include <memory>
#include <string>

#include "content/streamer_rtmp/coded_packet_source.h"
#include "content/streamer_rtmp/rtmp_session.h"

namespace XER::Content::StreamerRtmp {

struct StreamerStats {
    std::uint64_t video_packets = 0;
    std::uint64_t audio_packets = 0;
    std::uint64_t bytes_sent = 0;
    double last_pts_ms = 0;
};

class MediaFileStreamer {
public:
    // |transport_factory|: production code passes a connected
    // RtmpSocketTransport; tests inject in-process fakes.
    using TransportFactory = std::function<RtmpTransport*()>;

    struct Options {
        // Pace output to the file's timestamps (like ffmpeg -re); when
        // false the file is pushed as fast as the socket drains.
        bool realtime = true;
        // Restart the source at EOF for continuous broadcast
        // (0 = play once, N = N extra loops, -1 = forever).
        int loop_count = 0;
        // Sleep hook for pacing — injectable for tests.
        std::function<void(int ms)> sleep_ms;
    };

    MediaFileStreamer() : MediaFileStreamer(MakeDefaultOptions()) {}
    explicit MediaFileStreamer(Options options);

    static Options MakeDefaultOptions() { return Options{}; }

    // Streams |file_path| to the publish endpoint the transport already
    // connected to (ConnectPublish is run here). Returns false on any
    // failure with |error| set. Blocks until EOF (or forever when
    // loop_count is -1 — cancel via the transport).
    // Timestamps keep increasing across loops: RTMP has no "rewind"
    // signal, so each loop continues the timeline where the file ended.
    bool StreamFile(const std::string& file_path, const RtmpUrl& url,
                    RtmpTransport* transport, std::string* error);

    const StreamerStats& stats() const { return stats_; }

private:
    bool SendSequenceHeaders(const StreamConfig& config,
                             std::string* error);

    Options options_;
    StreamerStats stats_;
    std::unique_ptr<RtmpSession> session_;
};

}  // namespace XER::Content::StreamerRtmp
