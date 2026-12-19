#pragma once

#include "image/core/image_buffer.h"
#include "wrapper/ffmpeg/ffmpeg_engine_bridge.h"

#include <cstring>
#include <memory>

namespace image {

inline std::shared_ptr<ImageBuffer> FFmpegFrameToRgbaBuffer(
    const XER::Bridge::FFmpeg::VideoFrameInfo& frame) {
    std::vector<uint8_t> rgba;
    if (!XER::Bridge::FFmpeg::ConvertVideoFrameToRgba(frame, &rgba, nullptr)) {
        return nullptr;
    }
    auto buffer = std::make_shared<ImageBuffer>(frame.width, frame.height, PixelFormat::RGBA8);
    if (buffer->DataSize() < rgba.size()) {
        return nullptr;
    }
    std::memcpy(buffer->Data(), rgba.data(), rgba.size());
    return buffer;
}

}  // namespace image
