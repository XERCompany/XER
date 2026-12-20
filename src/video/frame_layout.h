#pragma once

#include "frame.h"
#include <cstddef>
#include <limits>

namespace video::detail {

inline std::size_t ChromaExtent(int n) {
    return (static_cast<std::size_t>(n) + 1) / 2;
}

// Each 4:2:0 plane rounds both dimensions up independently.
inline std::size_t FrameBytes(int w, int h, PixelFormat format) {
    constexpr auto limit = std::numeric_limits<std::size_t>::max();
    if (w <= 0 || h <= 0 || static_cast<std::size_t>(w) > limit / h) return 0;
    const auto pixels = static_cast<std::size_t>(w) * h;
    switch (format) {
        case PixelFormat::BGRA8:
        case PixelFormat::RGBA8:
            if (w > std::numeric_limits<int>::max() / 4 || pixels > limit / 4) return 0;
            return pixels * 4;
        case PixelFormat::NV12:
        case PixelFormat::YUV420P: {
            const auto chroma = ChromaExtent(w) * ChromaExtent(h);
            if (chroma > (limit - pixels) / 2) return 0;
            return pixels + 2 * chroma;
        }
    }
    return 0;
}

}  // namespace video::detail
