#include "tiff_decoder.h"
#include "image/formats/ffmpeg_frame_rgba.h"
#include "wrapper/ffmpeg/ffmpeg_engine_bridge.h"
#include "flux/core/logger.h"
#include <cstring>
#include "image/formats/format_probe_utils.h"

namespace image {

int TiffDecoder::PageCount(const std::string& path) {
    return ProbePageCount(path);
}

std::shared_ptr<ImageBuffer>
TiffDecoder::DecodePage(const std::string& path, int page, ImageDescriptor& desc) {
    if (!XER::Bridge::FFmpeg::IsAvailable()) return nullptr;
    std::string err;
    std::vector<XER::Bridge::FFmpeg::VideoFrameInfo> frames;
    if (!XER::Bridge::FFmpeg::DecodeVideoFrames(path, 0, page+1, &frames, &err) ||
        frames.empty()) {
        XER::Flux::Core::Logger().Error("TiffDecoder", "Decode failed: " + err);
        return nullptr;
    }
    int idx = std::min(page, static_cast<int>(frames.size())-1);
    auto& fr = frames[idx];
    desc.width = fr.width;  
    desc.height = fr.height;
    desc.format = PixelFormat::RGBA8; 
    desc.format_name = "tiff";
    return FFmpegFrameToRgbaBuffer(fr);
}

}  // namespace image
