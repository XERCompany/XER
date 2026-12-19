#include "helper/compression_codec.h"
#include <absl/strings/escaping.h>
#include <cstdint>
#include <vector>

#include "xer_jni_common.h"

namespace XER::Jni {

Json InvokeCompression(const std::string& op, const Json& in) {
    if (op == "compressText") {
        const auto compressed = XER::Common::CompressionCodec::Compress(StringAt(in, "text"));
        if (!compressed) return Failure("zlib compression failed");
        std::string encoded;
        absl::Base64Escape(std::string(reinterpret_cast<const char*>(compressed->data()), compressed->size()), &encoded);
        return Success(encoded);
    }
    if (op == "decompressText") {
        std::string compressed;
        if (!absl::Base64Unescape(StringAt(in, "data"), &compressed)) return Failure("invalid base64 input");
        std::vector<std::uint8_t> bytes(compressed.begin(), compressed.end());
        const auto decompressed = XER::Common::CompressionCodec::DecompressToString(bytes);
        if (!decompressed) return Failure("zlib decompression failed");
        return Success(*decompressed);
    }
    return Failure("unknown compression operation: " + op);
}

}  // namespace XER::Jni
