#include "helper/buffer.h"
#include <absl/strings/escaping.h>
#include <cstdint>
#include <limits>
#include <vector>

#include "xer_jni_common.h"

namespace XER::Jni {

bool BufferFromJson(const Json& in, const std::string& key, XER::Helper::Buffer::Bytes* out, std::string* error) {
    std::vector<std::uint8_t> bytes;
    if (!DecodeBase64Bytes(in, key, &bytes, error)) return false;
    *out = std::move(bytes);
    return true;
}

Json InvokeBuffer(const std::string& op, const Json& in) {
    using Buffer = XER::Helper::Buffer;
    std::string error;
    Buffer::Bytes bytes;
    if (!BufferFromJson(in, "dataBase64", &bytes, &error)) return Failure(error);
    if (op == "hexEncode") return Success(Buffer::HexEncode(bytes));
    if (op == "concat") {
        std::vector<Buffer::ConstSpan> segments;
        segments.emplace_back(bytes.data(), bytes.size());
        std::vector<Buffer::Bytes> owned;
        if (in.Has("segmentsBase64") && in["segmentsBase64"].IsArray()) {
            for (const auto& item : in["segmentsBase64"].AsArray()) {
                std::string decoded;
                if (!item.IsString() || !absl::Base64Unescape(item.AsString(), &decoded)) {
                    return Failure("segmentsBase64 entries must be base64 strings");
                }
                owned.emplace_back(decoded.begin(), decoded.end());
            }
            for (const auto& segment : owned) segments.emplace_back(segment.data(), segment.size());
        }
        return Success(BytesToBase64(Buffer::Concat(segments)));
    }
    if (op == "slice") {
        const auto out = Buffer::Slice(bytes,
            static_cast<Buffer::SizeType>(NumberAt(in, "start")),
            in.Has("end") ? static_cast<Buffer::SizeType>(NumberAt(in, "end")) : std::numeric_limits<Buffer::SizeType>::max());
        return Success(BytesToBase64(out));
    }
    if (op == "indexOf" || op == "lastIndexOf" || op == "compare" || op == "equals") {
        Buffer::Bytes needle;
        if (!BufferFromJson(in, "needleBase64", &needle, &error)) return Failure(error);
        if (op == "indexOf") {
            return Success(static_cast<int64_t>(Buffer::IndexOf(bytes, needle, static_cast<Buffer::SizeType>(NumberAt(in, "offset")))));
        }
        if (op == "lastIndexOf") {
            const auto offset = in.Has("offset") ? static_cast<Buffer::SizeType>(NumberAt(in, "offset"))
                                                : std::numeric_limits<Buffer::SizeType>::max();
            return Success(static_cast<int64_t>(Buffer::LastIndexOf(bytes, needle, offset)));
        }
        if (op == "compare") return Success(Buffer::Compare(bytes, needle));
        return Success(Buffer::Equals(bytes, needle));
    }
    if (op == "swap16" || op == "swap32" || op == "swap64") {
        const bool ok = op == "swap16" ? Buffer::Swap16(bytes, &error)
                        : op == "swap32" ? Buffer::Swap32(bytes, &error)
                                         : Buffer::Swap64(bytes, &error);
        if (!ok) return Failure(error);
        return Success(BytesToBase64(bytes));
    }
    if (op == "utf8") return Success(Buffer::ToString(bytes, BoolAt(in, "normalize")));
    return Failure("unknown buffer operation: " + op);
}

}  // namespace XER::Jni
