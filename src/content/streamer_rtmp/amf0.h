/**
 * AMF0 codec for RTMP command messages (Adobe RTMP specification,
 * December 2012, section 3; AMF0 specification: object types are
 * Number 0x00 / Boolean 0x01 / String 0x02 / Object 0x03 / Null 0x05 /
 * ECMA Array 0x08, objects end with the 00 00 09 terminator).
 */
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace XER::Content::StreamerRtmp {

// Variant value for AMF0 data.
struct Amf0Value {
    enum class Type : std::uint8_t {
        kNumber, kBoolean, kString, kObject, kNull, kEcmaArray
    };
    Type type = Type::kNull;
    double number = 0;
    bool boolean = false;
    std::string string;
    std::map<std::string, Amf0Value> object;

    static Amf0Value Number(double v) {
        Amf0Value x; x.type = Type::kNumber; x.number = v; return x;
    }
    static Amf0Value Boolean(bool v) {
        Amf0Value x; x.type = Type::kBoolean; x.boolean = v; return x;
    }
    static Amf0Value String(std::string v) {
        Amf0Value x; x.type = Type::kString; x.string = std::move(v);
        return x;
    }
    static Amf0Value Object(std::map<std::string, Amf0Value> v) {
        Amf0Value x; x.type = Type::kObject; x.object = std::move(v);
        return x;
    }
    static Amf0Value Null() { return {}; }
    static Amf0Value EcmaArray(std::map<std::string, Amf0Value> v) {
        Amf0Value x; x.type = Type::kEcmaArray; x.object = std::move(v);
        return x;
    }
};

// Appends the AMF0 encoding of |value| to |out|.
void EncodeAmf0(const Amf0Value& value, std::vector<std::uint8_t>* out);

// Decodes one AMF0 value from |data| at |pos|; advances pos past the
// value. Returns false on malformed input.
bool DecodeAmf0(const std::vector<std::uint8_t>& data, std::size_t* pos,
                Amf0Value* out);

}  // namespace XER::Content::StreamerRtmp
