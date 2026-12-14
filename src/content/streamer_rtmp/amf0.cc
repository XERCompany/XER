#include "content/streamer_rtmp/amf0.h"

#include <cstring>

namespace XER::Content::StreamerRtmp {

namespace {

void AppendU16(std::uint16_t v, std::vector<std::uint8_t>* out) {
    out->push_back(static_cast<std::uint8_t>(v >> 8));
    out->push_back(static_cast<std::uint8_t>(v));
}

void AppendU32(std::uint32_t v, std::vector<std::uint8_t>* out) {
    out->push_back(static_cast<std::uint8_t>(v >> 24));
    out->push_back(static_cast<std::uint8_t>(v >> 16));
    out->push_back(static_cast<std::uint8_t>(v >> 8));
    out->push_back(static_cast<std::uint8_t>(v));
}

void EncodeObjectBody(const std::map<std::string, Amf0Value>& object,
                      std::vector<std::uint8_t>* out) {
    for (const auto& [key, value] : object) {
        AppendU16(static_cast<std::uint16_t>(key.size()), out);
        out->insert(out->end(), key.begin(), key.end());
        EncodeAmf0(value, out);
    }
    // Object end marker: 00 00 09.
    out->push_back(0);
    out->push_back(0);
    out->push_back(9);
}

bool ReadU16(const std::vector<std::uint8_t>& data, std::size_t* pos,
             std::uint16_t* out) {
    if (*pos + 2 > data.size()) return false;
    *out = static_cast<std::uint16_t>((data[*pos] << 8) | data[*pos + 1]);
    *pos += 2;
    return true;
}

bool DecodeObjectBody(const std::vector<std::uint8_t>& data,
                      std::size_t* pos,
                      std::map<std::string, Amf0Value>* out) {
    while (true) {
        // End marker 00 00 09.
        if (*pos + 3 <= data.size() && data[*pos] == 0 &&
            data[*pos + 1] == 0 && data[*pos + 2] == 9) {
            *pos += 3;
            return true;
        }
        std::uint16_t keylen = 0;
        if (!ReadU16(data, pos, &keylen)) return false;
        if (*pos + keylen > data.size()) return false;
        const std::string key(
            reinterpret_cast<const char*>(data.data() + *pos), keylen);
        *pos += keylen;
        Amf0Value value;
        if (!DecodeAmf0(data, pos, &value)) return false;
        (*out)[key] = std::move(value);
    }
}

}  // namespace

void EncodeAmf0(const Amf0Value& value, std::vector<std::uint8_t>* out) {
    switch (value.type) {
        case Amf0Value::Type::kNumber: {
            out->push_back(0x00);
            // IEEE 754 double, big-endian.
            std::uint64_t bits = 0;
            std::memcpy(&bits, &value.number, 8);
            for (int i = 7; i >= 0; --i)
                out->push_back(static_cast<std::uint8_t>(bits >> (i * 8)));
            break;
        }
        case Amf0Value::Type::kBoolean:
            out->push_back(0x01);
            out->push_back(value.boolean ? 1 : 0);
            break;
        case Amf0Value::Type::kString:
            out->push_back(0x02);
            AppendU16(static_cast<std::uint16_t>(value.string.size()), out);
            out->insert(out->end(), value.string.begin(),
                        value.string.end());
            break;
        case Amf0Value::Type::kObject:
            out->push_back(0x03);
            EncodeObjectBody(value.object, out);
            break;
        case Amf0Value::Type::kNull:
            out->push_back(0x05);
            break;
        case Amf0Value::Type::kEcmaArray:
            out->push_back(0x08);
            AppendU32(static_cast<std::uint32_t>(value.object.size()), out);
            EncodeObjectBody(value.object, out);
            break;
    }
}

bool DecodeAmf0(const std::vector<std::uint8_t>& data, std::size_t* pos,
                Amf0Value* out) {
    if (!out || *pos >= data.size()) return false;
    const std::uint8_t marker = data[(*pos)++];
    switch (marker) {
        case 0x00: {  // Number
            if (*pos + 8 > data.size()) return false;
            std::uint64_t bits = 0;
            for (int i = 0; i < 8; ++i)
                bits = (bits << 8) | data[(*pos)++];
            out->type = Amf0Value::Type::kNumber;
            std::memcpy(&out->number, &bits, 8);
            return true;
        }
        case 0x01: {  // Boolean
            if (*pos >= data.size()) return false;
            out->type = Amf0Value::Type::kBoolean;
            out->boolean = data[(*pos)++] != 0;
            return true;
        }
        case 0x02: {  // String
            std::uint16_t len = 0;
            if (!ReadU16(data, pos, &len)) return false;
            if (*pos + len > data.size()) return false;
            out->type = Amf0Value::Type::kString;
            out->string.assign(
                reinterpret_cast<const char*>(data.data() + *pos), len);
            *pos += len;
            return true;
        }
        case 0x03: {  // Object
            out->type = Amf0Value::Type::kObject;
            return DecodeObjectBody(data, pos, &out->object);
        }
        case 0x05:  // Null
            out->type = Amf0Value::Type::kNull;
            return true;
        case 0x08: {  // ECMA Array
            if (*pos + 4 > data.size()) return false;
            *pos += 4;  // count is advisory
            out->type = Amf0Value::Type::kEcmaArray;
            return DecodeObjectBody(data, pos, &out->object);
        }
        default:
            return false;
    }
}

}  // namespace XER::Content::StreamerRtmp
