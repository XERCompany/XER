#include "frame.h"

#include "frame_layout.h"
#include <utility>

namespace video {

Frame::Frame(int w, int h, PixelFormat fmt) {
    Allocate(w, h, fmt);
}

bool Frame::Allocate(int w, int h, PixelFormat fmt) {
    const auto bytes = detail::FrameBytes(w, h, fmt);
    if (!bytes || bytes > data_.max_size()) {
        Release();
        return false;
    }
    data_.assign(bytes, 0);
    meta_.width = w;
    meta_.height = h;
    meta_.format = fmt;
    return true;
}

bool Frame::Adopt(int w, int h, PixelFormat fmt,
                  std::vector<std::uint8_t>&& pixels) {
    const auto bytes = detail::FrameBytes(w, h, fmt);
    if (!bytes || pixels.size() != bytes) {
        Release();
        return false;
    }
    data_ = std::move(pixels);
    meta_.width = w;
    meta_.height = h;
    meta_.format = fmt;
    return true;
}

void Frame::Release() {
    data_.clear();
    meta_ = {};
}

int Frame::Stride() const {
    switch (meta_.format) {
        case PixelFormat::BGRA8:
        case PixelFormat::RGBA8: return meta_.width * 4;
        case PixelFormat::NV12:
        case PixelFormat::YUV420P: return meta_.width;
    }
    return meta_.width;
}

}  // namespace video