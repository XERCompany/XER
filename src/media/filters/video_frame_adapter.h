/**
 * VideoFrameAdapter — conversions between XER::Media::DecodedFrame and
 * video::Frame (src/video). Lets media components interoperate with the
 * video editor's frame types, ClipFrameCache and GPU path.
 */
#pragma once

#include "media/decoders/decoder.h"
#include "video/frame_layout.h"
#include <cstring>

namespace XER::Media {

inline video::Frame ToVideoFrame(const DecodedFrame& src) {
    video::Frame f;
    const auto bytes = video::detail::FrameBytes(src.width, src.height, video::PixelFormat::BGRA8);
    if (!bytes || src.pixels.size() < bytes ||
        !f.Allocate(src.width, src.height, video::PixelFormat::BGRA8)) return f;
    std::memcpy(f.Data(), src.pixels.data(), bytes);
    f.SetPts(src.timestamp);
    f.Meta().dts = src.timestamp;
    f.Meta().fps = src.duration > 0 ? 1000000.0 / src.duration : 0.0;
    return f;
}

inline DecodedFrame FromVideoFrame(const video::Frame& src) {
    DecodedFrame f;
    if (!src.IsValid() || src.Format() != video::PixelFormat::BGRA8 ||
        src.DataSize() != video::detail::FrameBytes(src.Width(), src.Height(), src.Format())) return f;
    f.width = src.Width();
    f.height = src.Height();
    f.timestamp = src.Pts();
    f.pixels.assign(src.Data(), src.Data() + src.DataSize());
    return f;
}

}  // namespace XER::Media
