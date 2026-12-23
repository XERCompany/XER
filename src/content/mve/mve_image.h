#pragma once

// MegaVisionEye core image types.
//
// MVE operates on its own lightweight grayscale/float image representation so
// every vision algorithm stays free of external imaging dependencies. The
// RGBA8 interop surface converts to/from the engine's ImageBuffer without
// pulling image/ headers into the algorithms themselves.

#include "media/base/video_types.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace image { class ImageBuffer; }

namespace XER::MVE {

// Reject nonpositive extents and storage-size overflow before allocating.
inline size_t ImageArea(int w, int h) {
    if (w <= 0 || h <= 0 || static_cast<size_t>(w) > std::numeric_limits<size_t>::max() / 4 / h) return 0;
    return static_cast<size_t>(w) * h;
}

struct GrayImage {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> pixels;  // row-major, one byte per pixel

    GrayImage() = default;
    GrayImage(int w, int h) : width(w), height(h), pixels(ImageArea(w, h), 0) {}

    bool Valid() const { return ImageArea(width, height) != 0 && pixels.size() >= ImageArea(width, height); }
    uint8_t At(int x, int y) const { return pixels[static_cast<size_t>(y) * width + x]; }
    uint8_t& At(int x, int y) { return pixels[static_cast<size_t>(y) * width + x]; }
    // Clamped read for border handling in filters.
    uint8_t AtClamped(int x, int y) const;
};

struct FloatImage {
    int width = 0;
    int height = 0;
    std::vector<float> pixels;

    FloatImage() = default;
    FloatImage(int w, int h) : width(w), height(h), pixels(ImageArea(w, h), 0.0f) {}

    bool Valid() const { return ImageArea(width, height) != 0 && pixels.size() >= ImageArea(width, height); }
    float At(int x, int y) const { return pixels[static_cast<size_t>(y) * width + x]; }
    float& At(int x, int y) { return pixels[static_cast<size_t>(y) * width + x]; }
};

struct RgbaImage {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> pixels;  // row-major RGBA8, 4 bytes per pixel

    RgbaImage() = default;
    RgbaImage(int w, int h) : width(w), height(h), pixels(ImageArea(w, h) * 4, 0) {}

    bool Valid() const { return ImageArea(width, height) != 0 && pixels.size() >= ImageArea(width, height) * 4; }
    const uint8_t* Pixel(int x, int y) const { return &pixels[(static_cast<size_t>(y) * width + x) * 4]; }
    uint8_t* Pixel(int x, int y) { return &pixels[(static_cast<size_t>(y) * width + x) * 4]; }
};

// Convert the packed formats of XER's image core to RGBA8. 16-bit samples
// are native-endian. Normalized RGBA32F is clamped to display range.
RgbaImage FromImageBuffer(const image::ImageBuffer& source);

// Write into a caller-owned, equally sized RGBA8/BGRA8 display buffer.
// A format or size mismatch leaves the destination unchanged.
bool CopyToImageBuffer(const RgbaImage& image, image::ImageBuffer& destination);

// One tightly packed XER media frame. YUV samples use limited-range BT.601.
RgbaImage FromVideoPixels(std::span<const uint8_t> data, int width, int height, Media::PixelFormat format);

// Copy an 8-bit Y plane, e.g. Android YUV_420_888, NV12/NV21 or YUV420P.
// Strides are bytes. Zero row_stride selects tightly packed rows.
GrayImage CopyLumaPlane(std::span<const uint8_t> data, int width, int height,
                        int row_stride = 0, int pixel_stride = 1);

// Packed YUV 4:2:2 with BT.601 limited-range samples. Width must be even.
enum class Yuv422Order { Yuyv, Uyvy };
RgbaImage FromYuv422(std::span<const uint8_t> data, int width, int height,
                     int row_stride = 0, Yuv422Order order = Yuv422Order::Yuyv);

// Rec.601 luma conversion; alpha is ignored.
GrayImage RgbaToGray(const RgbaImage& rgba);

// Bilinear resize. Color images are resized per-channel.
GrayImage ResizeBilinear(const GrayImage& src, int dst_w, int dst_h);
RgbaImage ResizeBilinear(const RgbaImage& src, int dst_w, int dst_h);

// Bilinear sub-pixel sample of a grayscale image at floating point coords.
// Returns 0 outside the image.
float SampleBilinear(const GrayImage& img, float x, float y);
void SampleBilinearRgba(const RgbaImage& img, float x, float y, uint8_t out[4]);

// Summed-area table for O(1) box statistics (used by adaptive thresholding
// and fast variance estimation). Table is (w+1)x(h+1) with a zero border.
struct IntegralImage {
    int width = 0;   // source width
    int height = 0;  // source height
    std::vector<uint64_t> sum;

    void Build(const GrayImage& img);
    // Inclusive-exclusive rectangle sum over [x0,x1) x [y0,y1), clamped.
    uint64_t RectSum(int x0, int y0, int x1, int y1) const;
};

}  // namespace XER::MVE
