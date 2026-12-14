#pragma once

// Shared weight-file codec detection for weight load/save paths. Extracted
// from identical anonymous-namespace copies in weight_loader.cc and
// weight_saver.cc.

#include <filesystem>
#include <string>

#include "helper/string_utils.h"

namespace XER::ModelsBuilder::Weights {

enum class WeightCodec { None, Zstd, Lz4, Snappy, Brotli };

inline WeightCodec CodecForPath(const std::string& filepath) {
    namespace fs = std::filesystem;
    const std::string ext = XER::Helper::String::ToLowerAscii(fs::path(filepath).extension().string());
    if (ext == ".zst") return WeightCodec::Zstd;
    if (ext == ".lz4") return WeightCodec::Lz4;
    if (ext == ".sz" || ext == ".snappy") return WeightCodec::Snappy;
    if (ext == ".br") return WeightCodec::Brotli;
    return WeightCodec::None;
}

}  // namespace XER::ModelsBuilder::Weights
