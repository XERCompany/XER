#include "mve_image.h"

#include "cuda/mve_cuda.h"
#include "image/core/image_buffer.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace XER::MVE {

uint8_t GrayImage::AtClamped(int x, int y) const {
    x = std::clamp(x, 0, width - 1);
    y = std::clamp(y, 0, height - 1);
    return pixels[static_cast<size_t>(y) * width + x];
}

GrayImage CopyLumaPlane(std::span<const uint8_t> data, int width, int height,
                        int row_stride, int pixel_stride) {
    if (!ImageArea(width, height) || pixel_stride < 1 || row_stride < 0) return {};
    const uint64_t row_bytes = static_cast<uint64_t>(width - 1) * pixel_stride + 1;
    const uint64_t stride = row_stride ? row_stride : static_cast<uint64_t>(width) * pixel_stride;
    if (stride < row_bytes || row_bytes > data.size() ||
        static_cast<uint64_t>(height - 1) > (data.size() - row_bytes) / stride) return {};
    GrayImage out(width, height);
    for (int y = 0; y < height; ++y) {
        const auto* row = data.data() + static_cast<size_t>(y * stride);
        if (pixel_stride == 1) std::memcpy(&out.At(0, y), row, width);
        else for (int x = 0; x < width; ++x) out.At(x, y) = row[static_cast<size_t>(x) * pixel_stride];
    }
    return out;
}

static void WriteYuv601(uint8_t* pixel, int y, int u, int v) {
    auto channel = [](int value) { return static_cast<uint8_t>(std::clamp((value + 128) >> 8, 0, 255)); };
    const int light = 298 * (y - 16);
    u -= 128;
    v -= 128;
    pixel[0] = channel(light + 409 * v);
    pixel[1] = channel(light - 100 * u - 208 * v);
    pixel[2] = channel(light + 516 * u);
    pixel[3] = 255;
}

static RgbaImage FromYuv420(std::span<const uint8_t> data, int width, int height, bool interleaved) {
    const size_t area = ImageArea(width, height);
    if (!area || width % 2 || height % 2 || data.size() != area + area / 2) return {};
    RgbaImage out(width, height);
    const auto* u = data.data() + area;
    const auto* v = u + (interleaved ? 1 : area / 4);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const size_t chroma = (static_cast<size_t>(y / 2) * (width / 2) + x / 2) * (interleaved ? 2 : 1);
            WriteYuv601(out.Pixel(x, y), data[static_cast<size_t>(y) * width + x], u[chroma], v[chroma]);
        }
    }
    return out;
}

RgbaImage FromYuv422(std::span<const uint8_t> data, int width, int height,
                     int row_stride, Yuv422Order order) {
    if (!ImageArea(width, height) || width % 2 || row_stride < 0) return {};
    const size_t bytes = static_cast<size_t>(width) * 2;
    const size_t stride = row_stride ? static_cast<size_t>(row_stride) : bytes;
    if (stride < bytes || data.size() < bytes ||
        static_cast<size_t>(height - 1) > (data.size() - bytes) / stride) return {};
    RgbaImage out(width, height);
    const int luma = order == Yuv422Order::Yuyv ? 0 : 1;
    for (int y = 0; y < height; ++y) {
        const auto* pair = data.data() + stride * y;
        for (int x = 0; x < width; x += 2, pair += 4) {
            for (int i = 0; i < 2; ++i) {
                WriteYuv601(out.Pixel(x + i, y), pair[luma + 2 * i], pair[1 - luma], pair[3 - luma]);
            }
        }
    }
    return out;
}

static void CopyPacked32(const uint8_t* src, uint8_t* dst, size_t area, bool swap_rb) {
    if (!swap_rb) {
        std::memcpy(dst, src, area * 4);
        return;
    }
    for (size_t i = 0; i < area; ++i, src += 4, dst += 4) {
        dst[0] = src[2];
        dst[1] = src[1];
        dst[2] = src[0];
        dst[3] = src[3];
    }
}

RgbaImage FromVideoPixels(std::span<const uint8_t> data, int width, int height, Media::PixelFormat format) {
    using enum Media::PixelFormat;
    const size_t area = ImageArea(width, height);
    if (format == kI420 || format == kNV12) return FromYuv420(data, width, height, format == kNV12);
    if (format == kYUY2 && data.size() == area * 2) return FromYuv422(data, width, height);
    if (!area || data.size() != area * 4 || (format != kRGBA && format != kBGRA)) return {};
    RgbaImage out(width, height);
    CopyPacked32(data.data(), out.pixels.data(), area, format == kBGRA);
    return out;
}

bool CopyToImageBuffer(const RgbaImage& src, image::ImageBuffer& dst) {
    using enum image::PixelFormat;
    const size_t area = ImageArea(src.width, src.height);
    if (!src.Valid() || src.width != dst.Width() || src.height != dst.Height() ||
        (dst.Format() != RGBA8 && dst.Format() != BGRA8) || dst.DataSize() < area * 4) return false;
    CopyPacked32(src.pixels.data(), dst.Data(), area, dst.Format() == BGRA8);
    return true;
}

RgbaImage FromImageBuffer(const image::ImageBuffer& source) {
    using enum image::PixelFormat;
    const size_t area = ImageArea(source.Width(), source.Height());
    if (!area) return {};
    const auto format = source.Format();
    size_t bytes = 0;
    switch (format) {
        case Gray8: bytes = 1; break;
        case Gray16: bytes = 2; break;
        case RGB8: case BGR8: bytes = 3; break;
        case RGBA8: case BGRA8:
            if (source.DataSize() < area * 4) return {};
            return FromVideoPixels({source.Data(), area * 4}, source.Width(), source.Height(),
                                   format == RGBA8 ? Media::PixelFormat::kRGBA : Media::PixelFormat::kBGRA);
        case RGBA16: bytes = 8; break;
        case RGBA32F: bytes = 16; break;
        default: return {};
    }
    const bool float_plane = format == RGBA32F && source.FloatData().size() >= area * 4;
    if (!float_plane && source.DataSize() / bytes < area) return {};
    RgbaImage out(source.Width(), source.Height());
    for (size_t i = 0; i < area; ++i) {
        auto* dst = out.pixels.data() + i * 4;
        const auto* src = float_plane ? nullptr : source.Data() + i * bytes;
        if (format == RGBA32F) {
            float pixel[4];
            if (float_plane) std::copy_n(source.FloatData().data() + i * 4, 4, pixel);
            else std::memcpy(pixel, src, sizeof(pixel));
            for (int c = 0; c < 4; ++c) {
                dst[c] = std::isfinite(pixel[c])
                    ? static_cast<uint8_t>(std::clamp(pixel[c], 0.0f, 1.0f) * 255 + 0.5f) : 0;
            }
        } else if (format == RGBA16 || format == Gray16) {
            for (size_t c = 0; c < bytes / 2; ++c) {
                uint16_t sample;
                std::memcpy(&sample, src + 2 * c, sizeof(sample));
                dst[c] = static_cast<uint8_t>((sample + 128) / 257);
            }
        } else if (format == Gray8) {
            dst[0] = src[0];
        } else {
            const bool blue_first = format == BGR8;
            dst[0] = src[blue_first ? 2 : 0];
            dst[1] = src[1];
            dst[2] = src[blue_first ? 0 : 2];
            dst[3] = 255;
        }
        if (format == Gray8 || format == Gray16) {
            dst[2] = dst[1] = dst[0];
            dst[3] = 255;
        }
    }
    return out;
}

GrayImage RgbaToGray(const RgbaImage& rgba) {
    if (!rgba.Valid()) return {};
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
    if (!src.Valid() || !ImageArea(dst_w, dst_h)) return {};
    GrayImage out(dst_w, dst_h);
    const float sx = static_cast<float>(src.width) / dst_w;
    const float sy = static_cast<float>(src.height) / dst_h;
    for (int y = 0; y < dst_h; ++y) {
        for (int x = 0; x < dst_w; ++x) {
            const float src_x = std::clamp((x + 0.5f) * sx - 0.5f, 0.0f, src.width - 1.0f);
            const float src_y = std::clamp((y + 0.5f) * sy - 0.5f, 0.0f, src.height - 1.0f);
            out.At(x, y) = static_cast<uint8_t>(std::clamp(SampleBilinear(src, src_x, src_y), 0.0f, 255.0f));
        }
    }
    return out;
}

RgbaImage ResizeBilinear(const RgbaImage& src, int dst_w, int dst_h) {
    if (!src.Valid() || !ImageArea(dst_w, dst_h)) return {};
    RgbaImage out(dst_w, dst_h);
    if (Cuda::ResizeRgbaBilinear(src.pixels.data(), src.width, src.height,
                                  out.pixels.data(), dst_w, dst_h)) return out;
    const float sx = static_cast<float>(src.width) / dst_w;
    const float sy = static_cast<float>(src.height) / dst_h;
    for (int y = 0; y < dst_h; ++y) {
        for (int x = 0; x < dst_w; ++x) {
            const float src_x = std::clamp((x + 0.5f) * sx - 0.5f, 0.0f, src.width - 1.0f);
            const float src_y = std::clamp((y + 0.5f) * sy - 0.5f, 0.0f, src.height - 1.0f);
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
