#include "image_buffer.h"
#include <cstring>
#include <algorithm>

namespace image {

ImageBuffer::ImageBuffer(int w, int h, PixelFormat fmt, ColorSpace cs)
    : width_(w), height_(h), fmt_(fmt), cs_(cs) {
    Allocate(w, h, fmt, cs);
}

void ImageBuffer::Allocate(int w, int h, PixelFormat fmt, ColorSpace cs) {
    const int bpp = BytesPerPixel(fmt);
    if (w <= 0 || h <= 0 || bpp <= 0 ||
        static_cast<std::size_t>(w) > data_.max_size() / bpp / h) {
        *this = ImageBuffer{};
        return;
    }
    const auto pixels = static_cast<std::size_t>(w) * h;
    if (fmt == PixelFormat::RGBA32F) {
        float_data_.assign(pixels * 4, 0.0f);
        data_.clear();
    } else {
        data_.assign(pixels * bpp, 0);
        float_data_.clear();
    }
    width_ = w;
    height_ = h;
    fmt_ = fmt;
    cs_ = cs;
}

void ImageBuffer::Clear(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (!IsValid()) return;
    if (fmt_ == PixelFormat::RGBA32F) {
        for (std::size_t i = 0; i < float_data_.size(); i += 4) {
            float_data_[i] = r / 255.0f;
            float_data_[i + 1] = g / 255.0f;
            float_data_[i + 2] = b / 255.0f;
            float_data_[i + 3] = a / 255.0f;
        }
    } else if (fmt_ == PixelFormat::RGBA8 || fmt_ == PixelFormat::BGRA8) {
        for (std::size_t i = 0, n = data_.size() / 4; i < n; ++i) {
            data_[i*4+0] = (fmt_ == PixelFormat::BGRA8) ? b : r;
            data_[i*4+1] = g;
            data_[i*4+2] = (fmt_ == PixelFormat::BGRA8) ? r : b;
            data_[i*4+3] = a;
        }
    } else {
        std::fill(data_.begin(), data_.end(), uint8_t(0));
    }
}

void ImageBuffer::ApplyColorSpace(ColorSpace dst) {
    if (fmt_ != PixelFormat::RGBA8 && fmt_ != PixelFormat::BGRA8) return;
    ConvertColorSpace(data_, width_, height_, cs_, dst);
    cs_ = dst;
}

void ImageBuffer::ApplyLUT(const std::vector<uint8_t>& lr,
                            const std::vector<uint8_t>& lg,
                            const std::vector<uint8_t>& lb) {
    if (fmt_ == PixelFormat::RGBA8) image::ApplyLUT(data_, width_, height_, lr, lg, lb);
    if (fmt_ == PixelFormat::BGRA8) image::ApplyLUT(data_, width_, height_, lb, lg, lr);
}

ImageBuffer ImageBuffer::Clone() const {
    ImageBuffer c;
    c.width_      = width_;
    c.height_     = height_;
    c.fmt_        = fmt_;
    c.cs_         = cs_;
    c.data_       = data_;
    c.float_data_ = float_data_;
    return c;
}

void ImageBuffer::FlipVertical() {
    if (!IsValid()) return;
    const std::size_t stride = DataSize() / height_;
    for (int y = 0; y < height_ / 2; ++y) {
        uint8_t* top = Data() + y * stride;
        uint8_t* bot = Data() + (height_ - 1 - y) * stride;
        std::swap_ranges(top, top + stride, bot);
    }
}

}  // namespace image
