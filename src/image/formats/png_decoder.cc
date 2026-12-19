#include "png_decoder.h"
#include "image/formats/ffmpeg_frame_rgba.h"
#include "wrapper/ffmpeg/ffmpeg_engine_bridge.h"
#include "flux/core/logger.h"
#include <cstring>

namespace image {

std::shared_ptr<ImageBuffer> PngDecoder::Decode(const std::string& path,
                                                  ImageDescriptor& desc) {
    if (!XER::Bridge::FFmpeg::IsAvailable()) return nullptr;
    std::string err;
    std::vector<XER::Bridge::FFmpeg::VideoFrameInfo> frames;
    if (!XER::Bridge::FFmpeg::DecodeVideoFrames(path, 0, 1, &frames, &err) ||
        frames.empty()) {
        XER::Flux::Core::Logger().Error("PngDecoder", "Decode failed: " + err);
        return nullptr;
    }
    auto& fr = frames[0];
    desc.width = fr.width;  desc.height = fr.height;
    desc.format = PixelFormat::RGBA8;  desc.format_name = "png";
    return FFmpegFrameToRgbaBuffer(fr);
}

std::shared_ptr<ImageBuffer> PngDecoder::DecodeMemory(const uint8_t*, std::size_t,
                                                        ImageDescriptor&) {
    return nullptr;
}

}  // namespace image
