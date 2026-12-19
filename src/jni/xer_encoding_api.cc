#include "content/hex/hex.h"
#include <absl/strings/escaping.h>

#include "xer_jni_common.h"

namespace XER::Jni {

Json InvokeEncoding(const std::string& op, const Json& in) {
    const std::string data = StringAt(in, "data");
    if (op == "hexEncode") return Success(XER::Content::Hex::Encode(data, BoolAt(in, "upper")));
    if (op == "hexDump") return Success(XER::Content::Hex::Dump(data, static_cast<int>(NumberAt(in, "bytesPerLine", 16))));
    if (op == "hexDecode") {
        std::string decoded;
        std::string error;
        if (!XER::Content::Hex::Decode(data, &decoded, &error)) return Failure(error);
        return Success(BytesToJson(decoded));
    }
    if (op == "base64Encode") {
        std::string encoded;
        absl::Base64Escape(data, &encoded);
        return Success(encoded);
    }
    if (op == "base64Decode") {
        std::string decoded;
        if (!absl::Base64Unescape(data, &decoded)) return Failure("invalid base64 input");
        return Success(BytesToJson(decoded));
    }
    return Failure("unknown encoding operation: " + op);
}

}  // namespace XER::Jni
