/**
 * RtmpSession — client-side RTMP publish session over the project's
 * socket API (XER::Network::Socket::TcpClientSocket /
 * SocketStream). Implements the spec publish flow:
 *
 *   handshake (C0C1/S0S1S2/C2)
 *   → connect(app) command on chunk stream 3
 *   → window ack size / set chunk size / set peer bandwidth
 *   → createStream → publish(streamKey) on message stream 1
 *   → type 8/9 media messages
 *
 * Transport is injected as a byte-pipe interface so session logic is
 * testable in-process; the production path wires it to the project's
 * TcpClientSocket.
 */
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "content/streamer_rtmp/amf0.h"
#include "content/streamer_rtmp/rtmp_chunk.h"

namespace XER::Content::StreamerRtmp {

// Byte transport: WriteAll must push everything; ReadExact pulls exactly
// n bytes (blocking). Implemented over SocketStream in rtmp_transport.cc.
class RtmpTransport {
public:
    virtual ~RtmpTransport() = default;
    virtual bool WriteAll(const std::uint8_t* data, std::size_t len,
                          std::string* error) = 0;
    virtual bool ReadExact(std::vector<std::uint8_t>* out, std::size_t n,
                           std::string* error) = 0;
};

// Parses rtmp://host[:port]/app/streamKey URLs (port defaults 1935).
struct RtmpUrl {
    std::string host;
    std::uint16_t port = 1935;
    std::string app;
    std::string stream_key;
    bool tls = false;  // rtmps:// — TLS transport, default port 443
    bool valid = false;
};
RtmpUrl ParseRtmpUrl(const std::string& url);

class RtmpSession {
public:
    explicit RtmpSession(RtmpTransport* transport);

    // Full publish setup: handshake + connect + createStream + publish.
    bool ConnectPublish(const RtmpUrl& url, std::string* error);

    // Sends one media message (type 8/9) on the publish stream.
    bool SendMedia(const RtmpMessage& msg, std::string* error);

    // onMetaData data message (spec 7.3.1: sent before the first media).
    // duration/sample_rate/channels are what players show in their
    // metadata panels — 0/unknown values are omitted from the object.
    bool SendMetadata(double width, double height, double fps,
                      std::string* error);
    void SetMediaInfo(double duration_seconds, int audio_sample_rate,
                      int audio_channels) {
        duration_seconds_ = duration_seconds;
        audio_sample_rate_ = audio_sample_rate;
        audio_channels_ = audio_channels;
    }

    bool connected() const { return connected_; }
    std::uint32_t publish_stream_id() const { return publish_stream_id_; }

    // Codec ids for onMetaData (FLV codec numbering); defaults AVC/AAC.
    void SetCodecs(int video_codec, int audio_codec) {
        video_codec_ = video_codec;
        audio_codec_ = audio_codec;
    }

private:
    bool SendCommand(const std::string& name, double transaction_id,
                     const std::vector<Amf0Value>& extra, std::string* error);
    bool PumpUntilCommandResult(double want_transaction, std::string* error);
    bool HandleControlMessage(const RtmpMessage& msg, std::string* error);

    RtmpTransport* transport_;
    RtmpChunkWriter writer_;
    RtmpChunkReader reader_;
    bool connected_ = false;
    std::uint32_t publish_stream_id_ = 1;
    int video_codec_ = 7;
    int audio_codec_ = 10;
    double duration_seconds_ = 0.0;
    int audio_sample_rate_ = 0;
    int audio_channels_ = 0;
};

}  // namespace XER::Content::StreamerRtmp
