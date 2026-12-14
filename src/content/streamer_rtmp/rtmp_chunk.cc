#include "content/streamer_rtmp/rtmp_chunk.h"

#include <cstring>
#include <random>

namespace XER::Content::StreamerRtmp {

namespace {

void AppendU24BE(std::uint32_t v, std::vector<std::uint8_t>* out) {
    out->push_back(static_cast<std::uint8_t>(v >> 16));
    out->push_back(static_cast<std::uint8_t>(v >> 8));
    out->push_back(static_cast<std::uint8_t>(v));
}

std::uint32_t ReadU24BE(const std::uint8_t* p) {
    return (static_cast<std::uint32_t>(p[0]) << 16) |
           (static_cast<std::uint32_t>(p[1]) << 8) |
           static_cast<std::uint32_t>(p[2]);
}

}  // namespace

// ---- handshake ----

HandshakeC0C1 BuildHandshakeC0C1() {
    HandshakeC0C1 out;
    out.bytes.resize(1 + kRtmpHandshakeSize);
    out.bytes[0] = kRtmpVersion;
    std::mt19937 rng(std::random_device{}());
    // C1: time(4) + zero(4) + random(1528).
    out.bytes[1] = 0;
    out.bytes[2] = 0;
    out.bytes[3] = 0;
    out.bytes[4] = 0;
    for (std::size_t i = 5; i < 9; ++i) out.bytes[i] = 0;
    for (std::size_t i = 9; i < out.bytes.size(); ++i)
        out.bytes[i] = static_cast<std::uint8_t>(rng());
    return out;
}

bool ValidateS0(const std::vector<std::uint8_t>& s0) {
    return !s0.empty() && s0[0] == kRtmpVersion;
}

std::vector<std::uint8_t> BuildHandshakeC2(const std::vector<std::uint8_t>& s1) {
    // Spec 5.2.3: C2 echoes S1 verbatim (time, time2, random echo).
    return s1;
}

// ---- writer ----

void RtmpChunkWriter::WriteMessage(const RtmpMessage& msg,
                                   std::vector<std::uint8_t>* out) {
    auto& state = states_[msg.chunk_stream_id];

    // Header compression choice (spec 6.1.2): fmt 0 for the first chunk
    // on a stream or when the stream id changed; fmt 1 when the message
    // header otherwise repeats; fmt 3 for continuation chunks.
    int fmt = 0;
    std::uint32_t timestamp_field = msg.timestamp;
    if (state.have_previous && state.stream_id == msg.stream_id &&
        state.type == msg.type &&
        state.length == msg.payload.size() &&
        msg.timestamp >= state.timestamp) {
        fmt = 2;  // only the timestamp delta matters
        timestamp_field = msg.timestamp - state.timestamp;
    } else if (state.have_previous && state.stream_id == msg.stream_id) {
        fmt = 1;
        timestamp_field = msg.timestamp >= state.timestamp
                              ? msg.timestamp - state.timestamp
                              : msg.timestamp;
    }

    const bool extended = timestamp_field >= 0xFFFFFF;
    if (extended) timestamp_field = 0xFFFFFF;

    const std::uint8_t csid = msg.chunk_stream_id;
    const std::size_t payload_len = msg.payload.size();

    std::size_t offset = 0;
    bool first = true;
    while (first || offset < payload_len) {
        const std::size_t remaining = payload_len - offset;
        const std::size_t n = remaining < chunk_size_ ? remaining
                                                      : chunk_size_;
        const int chunk_fmt = first ? fmt : 3;

        // Basic header: csids 2-63 fit one byte (spec 6.1.1).
        out->push_back(static_cast<std::uint8_t>((chunk_fmt << 6) |
                                                 (csid & 0x3f)));
        if (chunk_fmt == 0) {
            AppendU24BE(timestamp_field, out);
            AppendU24BE(static_cast<std::uint32_t>(payload_len), out);
            out->push_back(msg.type);
            // Message stream id, little-endian 4 bytes.
            out->push_back(static_cast<std::uint8_t>(msg.stream_id));
            out->push_back(static_cast<std::uint8_t>(msg.stream_id >> 8));
            out->push_back(static_cast<std::uint8_t>(msg.stream_id >> 16));
            out->push_back(static_cast<std::uint8_t>(msg.stream_id >> 24));
        } else if (chunk_fmt == 1) {
            AppendU24BE(timestamp_field, out);
            AppendU24BE(static_cast<std::uint32_t>(payload_len), out);
            out->push_back(msg.type);
        } else if (chunk_fmt == 2) {
            AppendU24BE(timestamp_field, out);
        }
        if (extended)
            for (int i = 3; i >= 0; --i)
                out->push_back(static_cast<std::uint8_t>(
                    (first ? timestamp_field : msg.timestamp) >> (i * 8)));

        out->insert(out->end(), msg.payload.begin() + offset,
                    msg.payload.begin() + offset + n);
        offset += n;
        first = false;
        if (payload_len == 0) break;  // zero-length control messages
    }

    state.have_previous = true;
    state.timestamp = msg.timestamp;
    state.length = static_cast<std::uint32_t>(payload_len);
    state.type = msg.type;
    state.stream_id = msg.stream_id;
}

// ---- reader ----

std::vector<RtmpMessage> RtmpChunkReader::Feed(const std::uint8_t* data,
                                               std::size_t len) {
    buffer_.insert(buffer_.end(), data, data + len);
    return Drain();
}

std::vector<RtmpMessage> RtmpChunkReader::Drain() {
    std::vector<RtmpMessage> done;
    std::size_t pos = 0;
    while (pos < buffer_.size()) {
        const std::size_t chunk_start = pos;
        const std::uint8_t b0 = buffer_[pos++];
        const int fmt = b0 >> 6;
        std::uint8_t csid = b0 & 0x3f;
        if (csid == 0) {
            if (pos >= buffer_.size()) { pos = chunk_start; break; }
            csid = static_cast<std::uint8_t>(buffer_[pos++] + 64);
        } else if (csid == 1) {
            if (pos + 1 >= buffer_.size()) { pos = chunk_start; break; }
            csid = static_cast<std::uint8_t>(buffer_[pos] |
                                             (buffer_[pos + 1] << 8));
            pos += 2;
        }
        auto& part = partials_[csid];

        const std::size_t header_need =
            fmt == 0 ? 11 : fmt == 1 ? 7 : fmt == 2 ? 3 : 0;
        if (pos + header_need > buffer_.size()) { pos = chunk_start; break; }

        if (fmt == 0) {
            part.msg.timestamp = ReadU24BE(&buffer_[pos]);
            part.msg.payload.resize(ReadU24BE(&buffer_[pos + 3]));
            part.msg.type = buffer_[pos + 6];
            part.msg.stream_id =
                static_cast<std::uint32_t>(buffer_[pos + 7]) |
                (static_cast<std::uint32_t>(buffer_[pos + 8]) << 8) |
                (static_cast<std::uint32_t>(buffer_[pos + 9]) << 16) |
                (static_cast<std::uint32_t>(buffer_[pos + 10]) << 24);
            part.msg.chunk_stream_id = csid;
            part.received = 0;
            part.have_header = true;
            pos += 11;
        } else if (fmt == 1) {
            const std::uint32_t delta = ReadU24BE(&buffer_[pos]);
            part.msg.timestamp = part.prev_timestamp + delta;
            part.msg.payload.resize(ReadU24BE(&buffer_[pos + 3]));
            part.msg.type = buffer_[pos + 6];
            part.msg.stream_id = part.prev_stream_id;
            part.received = 0;
            part.have_header = true;
            pos += 7;
        } else if (fmt == 2) {
            const std::uint32_t delta = ReadU24BE(&buffer_[pos]);
            part.msg.timestamp = part.prev_timestamp + delta;
            pos += 3;
            // length/type/stream unchanged — payload continues new message
            part.received = 0;
        }
        // fmt 3: everything from previous header.

        // Extended timestamp.
        if ((fmt == 0 || fmt == 1 || fmt == 2) &&
            part.msg.timestamp == 0xFFFFFF) {
            if (pos + 4 > buffer_.size()) { pos = chunk_start; break; }
            part.msg.timestamp =
                (static_cast<std::uint32_t>(buffer_[pos]) << 24) |
                (static_cast<std::uint32_t>(buffer_[pos + 1]) << 16) |
                (static_cast<std::uint32_t>(buffer_[pos + 2]) << 8) |
                static_cast<std::uint32_t>(buffer_[pos + 3]);
            pos += 4;
        }

        if (!part.have_header && !part.prev_valid) {
            // Cannot continue a stream we never saw a header for.
            pos = chunk_start + 1;  // resync: drop one byte
            continue;
        }

        const std::size_t remaining =
            part.msg.payload.size() - part.received;
        const std::size_t want =
            remaining < chunk_size_ ? remaining : chunk_size_;
        if (pos + want > buffer_.size()) { pos = chunk_start; break; }

        std::memcpy(part.msg.payload.data() + part.received,
                    buffer_.data() + pos, want);
        part.received += want;
        pos += want;

        if (part.received == part.msg.payload.size()) {
            part.prev_timestamp = part.msg.timestamp;
            part.prev_length =
                static_cast<std::uint32_t>(part.msg.payload.size());
            part.prev_type = part.msg.type;
            part.prev_stream_id = part.msg.stream_id;
            part.prev_valid = true;
            done.push_back(part.msg);
            part.have_header = false;
            part.received = 0;
        }
    }
    if (pos > 0) buffer_.erase(buffer_.begin(), buffer_.begin() + pos);
    return done;
}

}  // namespace XER::Content::StreamerRtmp
