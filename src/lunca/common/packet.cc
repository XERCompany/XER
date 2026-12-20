#include "packet.h"
#include "helper/span_reader.h"
#include "helper/span_writer.h"

namespace Lunca::Common {

// AudioPacket implementation
AudioPacket::AudioPacket() {}

AudioPacket::AudioPacket(const AudioPacketHeader& header)
    : header_(header) {}

void AudioPacket::SetHeader(const AudioPacketHeader& header) {
    header_ = header;
}

const AudioPacketHeader& AudioPacket::GetHeader() const {
    return header_;
}

void AudioPacket::SetPayload(const std::vector<uint8_t>& payload) {
    payload_ = payload;
}

const std::vector<uint8_t>& AudioPacket::GetPayload() const {
    return payload_;
}

std::vector<uint8_t> AudioPacket::Serialize() const {
    std::vector<uint8_t> data;
    data.reserve(HEADER_SIZE + payload_.size());

    XER::Helper::SpanWriter writer(&data);
    writer.WriteU32(header_.stream_id);
    writer.WriteU16(header_.sequence);
    writer.WriteU16(header_.timestamp);

    // Append payload
    data.insert(data.end(), payload_.begin(), payload_.end());

    return data;
}

bool AudioPacket::Deserialize(const std::vector<uint8_t>& data) {
    AudioPacketHeader header;
    XER::Helper::SpanReader reader(data.data(), data.size());
    if (!reader.ReadU32(&header.stream_id) || !reader.ReadU16(&header.sequence) ||
        !reader.ReadU16(&header.timestamp) || !header.stream_id || reader.empty()) {
        return false;
    }
    std::vector<uint8_t> payload(data.begin() + HEADER_SIZE, data.end());
    payload_.swap(payload);
    header_ = header;
    return true;
}

size_t AudioPacket::GetTotalSize() const {
    return HEADER_SIZE + payload_.size();
}

bool AudioPacket::IsValid() const {
    return header_.stream_id != 0 && !payload_.empty();
}

} // namespace Lunca::Common
