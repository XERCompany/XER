#include "jpeg_decoder.h"
#include "image/formats/ffmpeg_frame_rgba.h"
#include "wrapper/ffmpeg/ffmpeg_engine_bridge.h"
#include "flux/core/logger.h"
#include <cstring>

namespace image {

static std::shared_ptr<ImageBuffer>
DecodeViaFFmpeg(const std::string& path, const std::string& fmt_name,
                ImageDescriptor& desc) {
    if (!XER::Bridge::FFmpeg::IsAvailable()) return nullptr;
    std::string err;
    std::vector<XER::Bridge::FFmpeg::VideoFrameInfo> frames;
    if (!XER::Bridge::FFmpeg::DecodeVideoFrames(path, 0, 1, &frames, &err) ||
        frames.empty()) {
        XER::Flux::Core::Logger().Error("ImageDecoder", fmt_name + " decode failed: " + err);
        return nullptr;
    }
    auto& fr = frames[0];
    desc.width  = fr.width;  desc.height = fr.height;
    desc.format = PixelFormat::RGBA8;  desc.format_name = fmt_name;
    return FFmpegFrameToRgbaBuffer(fr);
}

std::shared_ptr<ImageBuffer> JpegDecoder::Decode(const std::string& path,
                                                   ImageDescriptor& desc) {
    return DecodeViaFFmpeg(path, "jpeg", desc);
}

std::shared_ptr<ImageBuffer> JpegDecoder::DecodeMemory(const uint8_t*, std::size_t,
                                                         ImageDescriptor&) {
    return nullptr;  // FFmpeg bridge is file-based
}

}  // namespace image
