#include "mve_image.h"

#include "cuda/mve_cuda.h"

#include <algorithm>
#include <cmath>

namespace XER::MVE {

uint8_t GrayImage::AtClamped(int x, int y) const {
    x = std::clamp(x, 0, width - 1);
    y = std::clamp(y, 0, height - 1);
    return pixels[static_cast<size_t>(y) * width + x];
}

GrayImage RgbaToGray(const RgbaImage& rgba) {
    GrayImage out(rgba.width, rgba.height);
    const size_t count = static_cast<size_t>(rgba.width) * rgba.height;
    for (size_t i = 0; i < count; ++i) {
        const uint8_t r = rgba.pixels[i * 4 + 0];
        const uint8_t g = rgba.pixels[i * 4 + 1];
        const uint8_t b = rgba.pixels[i * 4 + 2];
        // Rec.601 luma in fixed point: (77R + 150G + 29B) >> 8
        out.pixels[i] = static_cast<uint8_t>((77 * r + 150 * g + 29 * b) >> 8);
    }
    return out;
}

float SampleBilinear(const GrayImage& img, float x, float y) {
    if (x < 0.0f || y < 0.0f || x > img.width - 1.0f || y > img.height - 1.0f) {
        return 0.0f;
    }
    const int x0 = static_cast<int>(x);
    const int y0 = static_cast<int>(y);
    const int x1 = std::min(x0 + 1, img.width - 1);
    const int y1 = std::min(y0 + 1, img.height - 1);
    const float fx = x - x0;
    const float fy = y - y0;
    const float v00 = img.At(x0, y0);
    const float v10 = img.At(x1, y0);
    const float v01 = img.At(x0, y1);
    const float v11 = img.At(x1, y1);
    return (v00 * (1.0f - fx) + v10 * fx) * (1.0f - fy) + (v01 * (1.0f - fx) + v11 * fx) * fy;
}

void SampleBilinearRgba(const RgbaImage& img, float x, float y, uint8_t out[4]) {
    out[0] = out[1] = out[2] = out[3] = 0;
    if (x < 0.0f || y < 0.0f || x > img.width - 1.0f || y > img.height - 1.0f) {
        return;
    }
    const int x0 = static_cast<int>(x);
    const int y0 = static_cast<int>(y);
    const int x1 = std::min(x0 + 1, img.width - 1);
    const int y1 = std::min(y0 + 1, img.height - 1);
    const float fx = x - x0;
    const float fy = y - y0;
    for (int c = 0; c < 4; ++c) {
        const float v00 = img.Pixel(x0, y0)[c];
        const float v10 = img.Pixel(x1, y0)[c];
        const float v01 = img.Pixel(x0, y1)[c];
        const float v11 = img.Pixel(x1, y1)[c];
        const float v = (v00 * (1.0f - fx) + v10 * fx) * (1.0f - fy) +
                        (v01 * (1.0f - fx) + v11 * fx) * fy;
        out[c] = static_cast<uint8_t>(std::clamp(v, 0.0f, 255.0f));
    }
}

GrayImage ResizeBilinear(const GrayImage& src, int dst_w, int dst_h) {
    GrayImage out(dst_w, dst_h);
    if (!src.Valid() || dst_w <= 0 || dst_h <= 0) {
        return out;
    }
    const float sx = static_cast<float>(src.width) / dst_w;
    const float sy = static_cast<float>(src.height) / dst_h;
    for (int y = 0; y < dst_h; ++y) {
        for (int x = 0; x < dst_w; ++x) {
            const float src_x = (x + 0.5f) * sx - 0.5f;
            const float src_y = (y + 0.5f) * sy - 0.5f;
            out.At(x, y) = static_cast<uint8_t>(std::clamp(SampleBilinear(src, src_x, src_y), 0.0f, 255.0f));
        }
    }
    return out;
}

RgbaImage ResizeBilinear(const RgbaImage& src, int dst_w, int dst_h) {
    if (src.Valid()) {
        RgbaImage gpu(dst_w, dst_h);
        if (Cuda::ResizeRgbaBilinear(src.pixels.data(), src.width, src.height,
                                     gpu.pixels.data(), dst_w, dst_h)) {
            return gpu;
        }
    }
    RgbaImage out(dst_w, dst_h);
    if (!src.Valid() || dst_w <= 0 || dst_h <= 0) {
        return out;
    }
    const float sx = static_cast<float>(src.width) / dst_w;
    const float sy = static_cast<float>(src.height) / dst_h;
    for (int y = 0; y < dst_h; ++y) {
        for (int x = 0; x < dst_w; ++x) {
            const float src_x = (x + 0.5f) * sx - 0.5f;
            const float src_y = (y + 0.5f) * sy - 0.5f;
            SampleBilinearRgba(src, src_x, src_y, out.Pixel(x, y));
        }
    }
    return out;
}

void IntegralImage::Build(const GrayImage& img) {
    width = img.width;
    height = img.height;
    sum.assign(static_cast<size_t>(width + 1) * (height + 1), 0);
    const int stride = width + 1;
    for (int y = 0; y < height; ++y) {
        uint64_t row = 0;
        for (int x = 0; x < width; ++x) {
            row += img.At(x, y);
            sum[static_cast<size_t>(y + 1) * stride + (x + 1)] =
                sum[static_cast<size_t>(y) * stride + (x + 1)] + row;
        }
    }
}

uint64_t IntegralImage::RectSum(int x0, int y0, int x1, int y1) const {
    x0 = std::clamp(x0, 0, width);
    x1 = std::clamp(x1, 0, width);
    y0 = std::clamp(y0, 0, height);
    y1 = std::clamp(y1, 0, height);
    if (x1 <= x0 || y1 <= y0) {
        return 0;
    }
    const int stride = width + 1;
    const uint64_t a = sum[static_cast<size_t>(y1) * stride + x1];
    const uint64_t b = sum[static_cast<size_t>(y0) * stride + x1];
    const uint64_t c = sum[static_cast<size_t>(y1) * stride + x0];
    const uint64_t d = sum[static_cast<size_t>(y0) * stride + x0];
    return a - b - c + d;
}

}  // namespace XER::MVE
