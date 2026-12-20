#include "media/filters/video_frame_adapter.h"
#include "frame_render/frame_render.h"
#include "image/core/image_buffer.h"
#include "image/core/image_manager.h"
#include "image/io/image_loader.h"
#include "image/effects/filters/color_matrix_filter.h"
#include "image/effects/vfx/displacement_map.h"
#include "check.h"
#include <algorithm>
#include <climits>

// Isolate the cache contract from optional file codecs.
static int decode_count = 0;
std::shared_ptr<image::ImageBuffer> image::ImageLoader::Load(
    const std::string& path, ImageDescriptor& desc) {
    if (path.empty()) return nullptr;
    desc.source_path = path;
    desc.width = ++decode_count;
    desc.height = 1;
    return std::make_shared<ImageBuffer>(desc.width, desc.height);
}

int main() {
    auto& cache = image::ImageManager::Instance();
    image::ImageDescriptor desc;
    auto first = cache.Load("test", desc);
    CHECK(first && desc.width == 1 && cache.CacheSize() == 1);
    desc = {};
    CHECK(cache.Load("test", desc) == first && desc.source_path == "test" && decode_count == 1);
    auto second = cache.Reload("test");
    CHECK(second && second != first && cache.Load("test", desc) == second && desc.width == 2);
    CHECK(!cache.Load("", desc) && desc.source_path.empty());
    cache.Evict("test");
    CHECK(cache.CacheSize() == 0);

    using XER::FrameRender::Service;
    using video::PixelFormat;
    for (int h = 1; h <= 7; ++h) {
        for (int w = 1; w <= 7; ++w) {
            std::vector<std::uint8_t> expected;
            for (auto fmt : {PixelFormat::YUV420P, PixelFormat::NV12}) {
                video::Frame frame(w, h, fmt);
                const int n = ((w + 1) / 2) * ((h + 1) / 2);
                CHECK(frame.DataSize() == static_cast<std::size_t>(w * h + 2 * n));
                std::fill_n(frame.Data(), w * h, 128);
                auto uv = frame.Data() + w * h;
                for (int i = 0; i < n; ++i) {
                    uv[fmt == PixelFormat::NV12 ? 2 * i : i] = 128 + i;
                    uv[fmt == PixelFormat::NV12 ? 2 * i + 1 : n + i] = 128 - i;
                }
                int width = 0, height = 0;
                std::vector<std::uint8_t> out;
                CHECK(Service::Normalize(frame, &out, &width, &height));
                CHECK(width == w && height == h && out.size() == std::size_t(w * h * 4));
                CHECK(out.back() == 255 && (expected.empty() || expected == out));
                expected = out;
                const auto bytes = frame.DataSize();
                CHECK(frame.Adopt(w, h, fmt, std::vector<std::uint8_t>(bytes)));
                CHECK(!frame.Adopt(w, h, fmt, std::vector<std::uint8_t>(bytes - 1)));
                CHECK(!frame.IsValid());
            }
        }
    }
    XER::Media::DecodedFrame decoded;
    decoded.width = decoded.height = 1;
    decoded.pixels = {1, 2, 3};
    CHECK(!ToVideoFrame(decoded).IsValid());
    decoded.pixels.push_back(4);
    CHECK(XER::Media::FromVideoFrame(ToVideoFrame(decoded)).pixels == decoded.pixels);
    video::Frame invalid;
    CHECK(!invalid.Allocate(INT_MAX, 1, PixelFormat::RGBA8));
    CHECK(!invalid.Adopt(1, 1, static_cast<PixelFormat>(255), {}));

    image::ImageBuffer img(1, 2, image::PixelFormat::BGRA8);
    std::vector<std::uint8_t> red(256, 1), green(256, 2), blue(256, 3);
    img.ApplyLUT(red, green, blue);
    CHECK(img.Data()[0] == 3 && img.Data()[2] == 1);
    img.Clear(255, 0, 0);
    image::ColorMatrixFilter::Grayscale().Apply(img);
    CHECK(img.Data()[0] == 54 && img.Data()[2] == 54);
    img.Allocate(1, 2, image::PixelFormat::RGBA32F);
    CHECK(img.IsValid() && img.FloatData().size() == 8 && img.DataSize() == 32);
    img.Clear(255, 0, 0);
    img.FloatData()[4] = 0.25f;
    img.FlipVertical();
    CHECK(img.FloatData()[0] == 0.25f && img.FloatData()[4] == 1.0f);
    img.Allocate(1, 1, image::PixelFormat::Gray8);
    img.ApplyLUT(red, green, blue);
    image::ColorMatrixFilter::Invert().Apply(img);
    image::DisplacementMap(img).Apply(img);
    CHECK(img.FloatData().empty() && img.DataSize() == 1 && img.Data()[0] == 0);
    img.Allocate(-1, 1);
    CHECK(!img.IsValid() && img.DataSize() == 0);
    img.Allocate(INT_MAX, INT_MAX, image::PixelFormat::RGBA32F);
    CHECK(!img.IsValid());
    std::vector<std::uint8_t> truncated{1,2,3};
    image::ApplyLUT(truncated, 1, 1, red, green, blue);
    CHECK(truncated.front() == 1);
}
