#pragma once
#include "pixel_format.h"
#include "color_space.h"
#include <vector>
#include <cstdint>
#include <climits>
#include <string>

namespace image {

/// In-memory image: packed RGBA8 by default, with optional HDR float data.
class ImageBuffer {
public:
    ImageBuffer() = default;
    ImageBuffer(int width, int height, PixelFormat fmt = PixelFormat::RGBA8,
                ColorSpace cs = ColorSpace::sRGB);

    bool IsValid() const {
        if (width_ <= 0 || height_ <= 0) return false;
        if (fmt_ == PixelFormat::RGBA32F)
            return float_data_.size() == static_cast<std::size_t>(width_) * height_ * 4;
        return !data_.empty();
    }
    int  Width()   const { return width_; }
    int  Height()  const { return height_; }
    PixelFormat Format()     const { return fmt_; }
    ColorSpace  GetColorSpace() const { return cs_; }

    uint8_t* Data() {
        return fmt_ == PixelFormat::RGBA32F
            ? reinterpret_cast<uint8_t*>(float_data_.data()) : data_.data();
    }
    const uint8_t* Data() const {
        return fmt_ == PixelFormat::RGBA32F
            ? reinterpret_cast<const uint8_t*>(float_data_.data()) : data_.data();
    }
    std::size_t DataSize() const {
        return fmt_ == PixelFormat::RGBA32F ? float_data_.size() * sizeof(float) : data_.size();
    }

    /// Reference to the HDR float plane (RGBA32F, 16 bytes per pixel).
    std::vector<float>&       FloatData()       { return float_data_; }
    const std::vector<float>& FloatData() const { return float_data_; }

    void Allocate(int w, int h, PixelFormat fmt = PixelFormat::RGBA8,
                  ColorSpace cs = ColorSpace::sRGB);
    void Clear(uint8_t r = 0, uint8_t g = 0, uint8_t b = 0, uint8_t a = 255);

    /// In-place color space conversion.
    void ApplyColorSpace(ColorSpace dst);
    void ApplyLUT(const std::vector<uint8_t>& lut_r,
                  const std::vector<uint8_t>& lut_g,
                  const std::vector<uint8_t>& lut_b);

    /// Deep copy.
    ImageBuffer Clone() const;

    /// Flip vertically (common when loading from OpenGL).
    void FlipVertical();

private:
    int                 width_  = 0;
    int                 height_ = 0;
    PixelFormat         fmt_    = PixelFormat::RGBA8;
    ColorSpace          cs_     = ColorSpace::sRGB;
    std::vector<uint8_t> data_;
    std::vector<float>   float_data_;
};

namespace detail {
// The effect kernels index four consecutive bytes per pixel using int.
inline bool SupportsPackedEffects(const ImageBuffer& img) {
    return img.IsValid() && (img.Format() == PixelFormat::RGBA8 ||
                            img.Format() == PixelFormat::BGRA8) &&
           img.DataSize() <= static_cast<std::size_t>(INT_MAX);
}
}  // namespace detail

}  // namespace image
