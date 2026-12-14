#include "media/router/cast_channel.h"

namespace XER::Media {

namespace {

// Protobuf wire-format helpers (Cast v2 uses a CastMessage protobuf;
// the encoding below implements exactly its field layout:
//   1 protocol_version : enum    (varint, always 0 = CASTV2_1_0)
//   2 source_id        : string
//   3 destination_id   : string
//   4 namespace        : string
//   5 payload_type     : enum    (varint: 0 = STRING, 1 = BINARY)
//   6 payload_utf8     : string
//   7 payload_binary   : bytes
// field numbers per the publicly documented .proto).

void AppendVarint(std::uint64_t v, std::vector<std::uint8_t>* out) {
    while (v >= 0x80) {
        out->push_back(static_cast<std::uint8_t>(v) | 0x80);
        v >>= 7;
    }
    out->push_back(static_cast<std::uint8_t>(v));
}

void AppendTag(std::uint32_t field, std::uint32_t wire,
               std::vector<std::uint8_t>* out) {
    AppendVarint((field << 3) | wire, out);
}

void AppendStringField(std::uint32_t field, const std::string& value,
                       std::vector<std::uint8_t>* out) {
    AppendTag(field, 2, out);  // wire type 2 = length-delimited
    AppendVarint(value.size(), out);
    out->insert(out->end(), value.begin(), value.end());
}

void AppendBytesField(std::uint32_t field,
                      const std::vector<std::uint8_t>& value,
                      std::vector<std::uint8_t>* out) {
    AppendTag(field, 2, out);
    AppendVarint(value.size(), out);
    out->insert(out->end(), value.begin(), value.end());
}

void AppendEnumField(std::uint32_t field, std::uint64_t value,
                     std::vector<std::uint8_t>* out) {
    AppendTag(field, 0, out);  // wire type 0 = varint
    AppendVarint(value, out);
}

bool ReadVarint(const std::uint8_t*& p, const std::uint8_t* end,
                std::uint64_t* out) {
    std::uint64_t v = 0;
    int shift = 0;
    while (p < end && shift < 64) {
        const std::uint8_t b = *p++;
        v |= static_cast<std::uint64_t>(b & 0x7f) << shift;
        if (!(b & 0x80)) {
            *out = v;
            return true;
        }
        shift += 7;
    }
    return false;
}

}  // namespace

std::vector<std::uint8_t> EncodeCastMessage(const CastMessage& msg) {
    std::vector<std::uint8_t> body;
    AppendEnumField(1, 0, &body);  // CASTV2_1_0
    AppendStringField(2, msg.source_id, &body);
    AppendStringField(3, msg.destination_id, &body);
    AppendStringField(4, msg.namespace_, &body);
    AppendEnumField(5,
                    msg.payload_type == CastMessage::PayloadType::kString
                        ? 0
                        : 1,
                    &body);
    if (msg.payload_type == CastMessage::PayloadType::kString)
        AppendStringField(6, msg.payload_utf8, &body);
    else
        AppendBytesField(7, msg.payload_binary, &body);

    // 4-byte big-endian length prefix.
    std::vector<std::uint8_t> out(4);
    const std::uint32_t n = static_cast<std::uint32_t>(body.size());
    out[0] = static_cast<std::uint8_t>(n >> 24);
    out[1] = static_cast<std::uint8_t>(n >> 16);
    out[2] = static_cast<std::uint8_t>(n >> 8);
    out[3] = static_cast<std::uint8_t>(n);
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

std::int64_t DecodeCastMessage(std::vector<std::uint8_t>& buffer,
                               CastMessage* out) {
    if (!out) return -1;
    if (buffer.size() < 4) return 0;
    const std::uint32_t n =
        (static_cast<std::uint32_t>(buffer[0]) << 24) |
        (static_cast<std::uint32_t>(buffer[1]) << 16) |
        (static_cast<std::uint32_t>(buffer[2]) << 8) |
        static_cast<std::uint32_t>(buffer[3]);
    if (n > 64 * 1024) return -1;  // Cast messages are small; sanity cap
    if (buffer.size() < 4 + n) return 0;

    const std::uint8_t* p = buffer.data() + 4;
    const std::uint8_t* end = p + n;
    while (p < end) {
        std::uint64_t tag = 0;
        if (!ReadVarint(p, end, &tag)) return -1;
        const std::uint32_t field = static_cast<std::uint32_t>(tag >> 3);
        const std::uint32_t wire = static_cast<std::uint32_t>(tag & 7);
        if (wire == 0) {  // varint
            std::uint64_t v = 0;
            if (!ReadVarint(p, end, &v)) return -1;
            if (field == 5)
                out->payload_type = v == 0
                                        ? CastMessage::PayloadType::kString
                                        : CastMessage::PayloadType::kBinary;
        } else if (wire == 2) {  // length-delimited
            std::uint64_t len = 0;
            if (!ReadVarint(p, end, &len)) return -1;
            if (static_cast<std::uint64_t>(end - p) < len) return -1;
            std::string s(reinterpret_cast<const char*>(p),
                          static_cast<std::size_t>(len));
            switch (field) {
                case 2: out->source_id = s; break;
                case 3: out->destination_id = s; break;
                case 4: out->namespace_ = s; break;
                case 6: out->payload_utf8 = s; break;
                case 7:
                    out->payload_binary.assign(p, p + len);
                    break;
                default: break;  // unknown fields skipped
            }
            p += len;
        } else {
            return -1;  // unexpected wire type in CastMessage
        }
    }
    const std::int64_t consumed = 4 + n;
    buffer.erase(buffer.begin(), buffer.begin() + consumed);
    return consumed;
}

}  // namespace XER::Media
