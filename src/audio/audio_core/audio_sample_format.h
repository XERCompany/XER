#pragma once

// Shared sample-format helpers for audio codec/container code. Extracted
// from copy-pasted anonymous-namespace implementations in
// audio_source_loader.cc and codec_ffmpeg_decode_helper.cc.

#include <cstddef>
#include <string>

#include "helper/string_utils.h"

namespace XER::Audio {

inline std::string CanonicalSampleFormat(std::string sample_format) {
    sample_format = XER::Helper::String::ToLowerAscii(sample_format);
    if (!sample_format.empty() && sample_format.back() == 'p') {
        sample_format.pop_back();
    }
    return sample_format;
}

inline size_t BytesPerSample(const std::string& sample_format) {
    const std::string canonical = CanonicalSampleFormat(sample_format);
    if (canonical == "u8") {
        return 1;
    }
    if (canonical == "s16") {
        return 2;
    }
    if (canonical == "s32" || canonical == "flt") {
        return 4;
    }
    if (canonical == "s64" || canonical == "dbl") {
        return 8;
    }
    return 0;
}

}  // namespace XER::Audio
