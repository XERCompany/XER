#include "media/gpu/av1_decoder.h"

#include <utility>

namespace XER::Media {

CodecId AV1Decoder::accelerated_codec() const {
    return CodecId::kAV1;
}

bool AV1Decoder::HardwareAvailable() const {
    // Probed at registration time via the accelerator factory; on this
    // build the D3D11VA/DXVA path reports unavailable until implemented.
    return false;
}

bool AV1Decoder::Initialize(const DemuxerStream& stream,
                                 std::string* error_out) {
    if (stream.type() != StreamType::kVideo) {
        if (error_out) *error_out = "not a video stream";
        return false;
    }
    if (!HardwareAvailable()) {
        if (error_out) *error_out = "hardware AV1 decode unavailable";
        return false;
    }
    return true;
}

void AV1Decoder::Decode(const DemuxerStream::ReadResult& unit,
                         DecodeCallback cb) {
    DecodePassthrough(unit, std::move(cb));
}

bool AV1Decoder::CanDecode(CodecId codec) const {
    return codec == CodecId::kAV1;
}

}  // namespace XER::Media
