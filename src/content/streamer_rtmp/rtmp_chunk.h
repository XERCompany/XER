/**
 * RTMP handshake + chunk stream protocol (Adobe RTMP spec v1.0,
 * sections 5-7).
 *
 * Handshake (5.2): after TCP connect, client sends C0 (version byte 3)
 * + C1 (1536 bytes: 4 time + 4 zero + 1528 random); server answers
 * S0 S1 S2; client sends C2 = echo of S1; handshake done.
 *
 * Chunking (6): messages are split into chunks of the negotiated size
 * (default 128). Each chunk starts with a basic header (fmt + chunk
 * stream id) followed by a message header whose length depends on fmt:
 *   fmt 0: 11 bytes — timestamp(3) length(3) type(1) stream id(4 LE)
 *   fmt 1: 7 bytes  — timestamp delta(3) length(3) type(1)
 *   fmt 2: 3 bytes  — timestamp delta(3)
 *   fmt 3: 0 bytes  — continuation / same as previous
 * Timestamps of 0xFFFFFF mean a 4-byte extended timestamp follows.
 *
 * Message types (spec 5.4): 1 SetChunkSize, 2 Abort, 3 Acknowledgement,
 * 4 UserControl, 5 WindowAckSize, 6 SetPeerBandwidth, 8 Audio, 9 Video,
 * 18 Data AMF0, 20 Command AMF0.
 */
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace XER::Content::StreamerRtmp {

inline constexpr std::uint8_t kRtmpVersion = 3;
inline constexpr std::size_t kRtmpHandshakeSize = 1536;
inline constexpr std::uint32_t kRtmpDefaultChunkSize = 128;

enum class RtmpMessageType : std::uint8_t {
    kSetChunkSize = 1,
    kAbort = 2,
    kAcknowledgement = 3,
    kUserControl = 4,
    kWindowAckSize = 5,
    kSetPeerBandwidth = 6,
    kAudio = 8,
    kVideo = 9,
    kDataAmf0 = 18,
    kCommandAmf0 = 20,
};

struct RtmpMessage {
    std::uint8_t type = 0;
    std::uint32_t timestamp = 0;       // milliseconds
    std::uint32_t stream_id = 0;       // message stream id (0 = control)
    std::uint8_t chunk_stream_id = 0;
    std::vector<std::uint8_t> payload;
};

// ---- handshake ----

struct HandshakeC0C1 {
    std::vector<std::uint8_t> bytes;  // 1 + 1536
};
// Builds C0+C1 (version 3, time + zero + random).
HandshakeC0C1 BuildHandshakeC0C1();
// Validates S0 (version) — returns false for non-RTMP servers.
bool ValidateS0(const std::vector<std::uint8_t>& s0);
// Builds C2 as the echo of S1 (spec 5.2.3: C2 = S1's time/time2/random).
std::vector<std::uint8_t> BuildHandshakeC2(const std::vector<std::uint8_t>& s1);

// ---- chunk stream writer ----

// Serializes messages into RTMP chunks. Stateful: tracks per-chunk-stream
// previous headers to emit compact fmt 1/2/3 chunks (spec 6.1.2).
class RtmpChunkWriter {
public:
    explicit RtmpChunkWriter(std::uint32_t chunk_size = kRtmpDefaultChunkSize)
        : chunk_size_(chunk_size) {}

    // Appends the chunked encoding of |msg| to |out|.
    void WriteMessage(const RtmpMessage& msg, std::vector<std::uint8_t>* out);

    void SetChunkSize(std::uint32_t size) { chunk_size_ = size; }
    std::uint32_t chunk_size() const { return chunk_size_; }

private:
    struct StreamState {
        bool have_previous = false;
        std::uint32_t timestamp = 0;
        std::uint32_t length = 0;
        std::uint8_t type = 0;
        std::uint32_t stream_id = 0;
    };
    std::uint32_t chunk_size_;
    std::map<std::uint8_t, StreamState> states_;
};

// ---- chunk stream reader ----

// Incremental chunk reassembly: feed bytes, complete messages come out.
class RtmpChunkReader {
public:
    // Returns complete messages parsed from the newly fed bytes.
    std::vector<RtmpMessage> Feed(const std::uint8_t* data, std::size_t len);

    void SetChunkSize(std::uint32_t size) { chunk_size_ = size; }

private:
    struct Partial {
        RtmpMessage msg;
        std::size_t received = 0;
        bool have_header = false;
        std::uint32_t prev_timestamp = 0;
        std::uint32_t prev_length = 0;
        std::uint8_t prev_type = 0;
        std::uint32_t prev_stream_id = 0;
        bool prev_valid = false;
    };
    std::vector<std::uint8_t> buffer_;
    std::map<std::uint8_t, Partial> partials_;
    std::uint32_t chunk_size_ = kRtmpDefaultChunkSize;

    std::vector<RtmpMessage> Drain();
};

}  // namespace XER::Content::StreamerRtmp
