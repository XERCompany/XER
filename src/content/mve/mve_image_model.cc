#include "mve_image_model.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace XER::MVE {
namespace {

bool Fail(std::string* error, const char* reason) {
    if (error) *error = reason;
    return false;
}

bool PlaneShape(const AI::Onnx::TensorView& out) {
    const auto& dims = out.dims;
    return dims.size() >= 2 && dims.size() <= 4 &&
           dims.back() > 0 && dims.back() <= 8192 &&
           dims[dims.size() - 2] > 0 && dims[dims.size() - 2] <= 8192;
}

// Map the central region directly to the requested shape. This bounds
// temporary storage even for very wide panoramas or tall screenshots.
RgbaImage ResizeCenterCrop(const RgbaImage& image, int w, int h) {
    const float scale = std::min(static_cast<float>(image.width) / w, static_cast<float>(image.height) / h);
    const float left = (image.width - scale * w) * 0.5f;
    const float top = (image.height - scale * h) * 0.5f;
    RgbaImage result(w, h);
    for (int y = 0; y < h; ++y) {
        const float sy = std::clamp(top + (y + 0.5f) * scale - 0.5f, 0.f, float(image.height - 1));
        for (int x = 0; x < w; ++x) {
            const float sx = std::clamp(left + (x + 0.5f) * scale - 0.5f, 0.f, float(image.width - 1));
            SampleBilinearRgba(image, sx, sy, result.Pixel(x, y));
        }
    }
    return result;
}

double Norm(std::span<const float> v) {
    double sq = 0;
    for (double value : v) sq += value * value;
    return std::isfinite(sq) ? std::sqrt(sq) : 0;
}

}  // namespace

bool ImageModel::Load(const std::string& path, const InferenceOptions& inference,
                      const ImageModelOptions& options, std::string* error) {
    for (int c = 0; c < 3; ++c) {
        if (!std::isfinite(options.mean[c]) || !std::isfinite(options.stddev[c]) || options.stddev[c] <= 0)
            return Fail(error, "invalid RGB normalization");
    }
    if (options.dynamic_width < 0 || options.dynamic_width > 4096 ||
        options.dynamic_height < 0 || options.dynamic_height > 4096)
        return Fail(error, "dynamic image dimensions must be between 0 and 4096");
    AI::Onnx::Session candidate;
    if (!candidate.LoadWithOptions(path, inference, error)) return false;
    const auto dims = candidate.InputDims(0);
    if (candidate.InputNames().size() != 1 || dims.size() != 4 || dims[0] > 1 ||
        (dims[1] > 0 && dims[1] != 3) || dims[2] > 4096 || dims[3] > 4096)
        return Fail(error, "expected one RGB input [1,3,H,W] up to 4096x4096");
    const auto& names = candidate.OutputNames();
    if (!options.output.empty() && std::find(names.begin(), names.end(), options.output) == names.end())
        return Fail(error, "unknown image model output");
    width_ = dims[3] > 0 ? static_cast<int>(dims[3]) : options.dynamic_width;
    height_ = dims[2] > 0 ? static_cast<int>(dims[2]) : options.dynamic_height;
    options_ = options;
    session_ = std::move(candidate);
    return true;
}

bool ImageModel::Run(const RgbaImage& image, AI::Onnx::TensorView& output, std::string* error,
                     bool center_crop) {
    return RunBatch({&image, 1}, output, error, center_crop);
}

bool ImageModel::RunBatch(std::span<const RgbaImage> images, AI::Onnx::TensorView& output,
                          std::string* error, bool center_crop) {
    if (error) error->clear();
    if (!session_.IsLoaded() || images.empty() || !images.front().Valid())
        return Fail(error, "missing model or invalid image");
    const int w = width_ ? width_ : images.front().width;
    const int h = height_ ? height_ : images.front().height;
    if (w > 4096 || h > 4096) return Fail(error, "model input exceeds 4096x4096");
    const size_t plane = ImageArea(w, h);
    if (images.size() > (64u * 1024 * 1024) / (3 * plane))
        return Fail(error, "image batch exceeds 256 MiB, reduce the batch size");
    input_buffer_.resize(images.size() * 3 * plane);
    for (size_t b = 0; b < images.size(); ++b) {
        const auto& image = images[b];
        if (!image.Valid()) return Fail(error, "invalid image in batch");
        RgbaImage resized;
        if (w != image.width || h != image.height) {
            const bool crop = center_crop && int64_t(image.width) * h != int64_t(image.height) * w;
            resized = crop ? ResizeCenterCrop(image, w, h) : ResizeBilinear(image, w, h);
            if (!resized.Valid()) return Fail(error, "could not resize input image");
        }
        const auto& pixels = resized.Valid() ? resized.pixels : image.pixels;
        for (size_t i = 0; i < plane; ++i) {
            for (size_t c = 0; c < 3; ++c) {
                input_buffer_[(3 * b + c) * plane + i] =
                    (pixels[4 * i + c] / 255.f - options_.mean[c]) / options_.stddev[c];
            }
        }
    }
    const std::vector<AI::Onnx::Input> inputs{{"", {int64_t(images.size()), 3, h, w}, input_buffer_.data()}};
    if (options_.output.empty()) {
        std::vector<AI::Onnx::TensorView> outputs;
        if (!session_.Run(inputs, &outputs, error) || outputs.empty()) {
            if (error && error->empty()) *error = "image model returned no floating-point outputs";
            return false;
        }
        output = std::move(outputs.front());
    } else if (!session_.RunOutput(inputs, options_.output, &output, error)) {
        return false;
    }
    const size_t count = output.ElementCount();
    if (!output.data || !count || count > 128u * 1024 * 1024)
        return Fail(error, "invalid image output size");
    if (!std::all_of(output.data, output.data + count, [](float v) { return std::isfinite(v); }))
        return Fail(error, "non-finite image model output");
    return true;
}

RgbaImage ImageModel::Enhance(const RgbaImage& image, std::string* error, int tile_size, int margin) {
    const int tw = width_ ? width_ : tile_size;
    const int th = height_ ? height_ : tile_size;
    if (!session_.IsLoaded() || !image.Valid() || tw < 1 || th < 1 || tw > 4096 || th > 4096 ||
        margin < 0 || margin > (std::min(tw, th) - 1) / 2 || ImageArea(image.width, image.height) > 64000000) {
        Fail(error, "invalid enhancement input, tile or margin");
        return {};
    }
    const int step_x = tw - 2 * margin, step_y = th - 2 * margin;
    const int64_t columns_needed = 1 + (image.width - 1) / step_x;
    const int64_t rows_needed = 1 + (image.height - 1) / step_y;
    if (columns_needed * rows_needed > 65536 ||
        columns_needed * rows_needed * tw * th > 512000000LL) {
        Fail(error, "too much tile overlap or too many tiles");
        return {};
    }
    RgbaImage tile(tw, th), result;
    int scale = 0;
    for (int y = 0; y < image.height; y += step_y) {
        for (int x = 0; x < image.width; x += step_x) {
            for (int j = 0; j < th; ++j) {
                const int sy = std::clamp(y + j - margin, 0, image.height - 1);
                for (int i = 0; i < tw; ++i) {
                    const int sx = std::clamp(x + i - margin, 0, image.width - 1);
                    std::copy_n(image.Pixel(sx, sy), 4, tile.Pixel(i, j));
                }
            }
            AI::Onnx::TensorView out;
            if (!Run(tile, out, error)) return {};
            const auto& d = out.dims;
            if (!PlaneShape(out) || d.size() != 4 || d[0] != 1 || d[1] != 3 ||
                d[2] % th || d[3] % tw || d[2] / th != d[3] / tw || d[2] / th > 4 ||
                (scale && d[2] / th != scale)) {
                Fail(error, "expected RGB enhancement output with uniform integer scale 1-4");
                return {};
            }
            if (!scale) {
                scale = static_cast<int>(d[2] / th);
                if (ImageArea(image.width, image.height) > 64000000u / (scale * scale)) {
                    Fail(error, "enhanced image exceeds 64 megapixels");
                    return {};
                }
                result = RgbaImage(image.width * scale, image.height * scale);
            }
            const size_t plane = static_cast<size_t>(d[2] * d[3]);
            const int rows = std::min(step_y, image.height - y) * scale;
            const int columns = std::min(step_x, image.width - x) * scale;
            for (int j = 0; j < rows; ++j) {
                for (int i = 0; i < columns; ++i) {
                    const size_t p = (j + margin * scale) * d[3] + i + margin * scale;
                    auto* target = result.Pixel(x * scale + i, y * scale + j);
                    for (int c = 0; c < 3; ++c) {
                        target[c] = static_cast<uint8_t>(std::clamp(out.data[c * plane + p], 0.f, 1.f) * 255 + 0.5f);
                    }
                    target[3] = image.Pixel(x + i / scale, y + j / scale)[3];
                }
            }
        }
    }
    return result;
}

GrayImage ImageModel::Segment(const RgbaImage& image, std::string* error, float threshold) {
    AI::Onnx::TensorView out;
    if (!Run(image, out, error)) return {};
    const auto& d = out.dims;
    if (!PlaneShape(out) || d.size() != 4 || d[0] != 1 || d[1] < 1 || d[1] > 256 || !std::isfinite(threshold)) {
        Fail(error, "expected segmentation scores [1,C,H,W] for up to 256 classes and a finite threshold");
        return {};
    }
    const int h = static_cast<int>(d[2]), w = static_cast<int>(d[3]);
    GrayImage mask(w, h);
    const size_t plane = mask.pixels.size();
    for (size_t i = 0; i < plane; ++i) {
        int best = 0;
        for (int c = 1; c < d[1]; ++c) {
            if (out.data[c * plane + i] > out.data[best * plane + i]) best = c;
        }
        mask.pixels[i] = d[1] == 1 ? (out.data[i] >= threshold ? 255 : 0) : static_cast<uint8_t>(best);
    }
    if (image.width == w && image.height == h) return mask;
    GrayImage labels(image.width, image.height);
    for (int y = 0; y < labels.height; ++y) {
        const int sy = static_cast<int>((2LL * y + 1) * h / (2LL * labels.height));
        for (int x = 0; x < labels.width; ++x) {
            const int sx = static_cast<int>((2LL * x + 1) * w / (2LL * labels.width));
            labels.At(x, y) = mask.At(sx, sy);
        }
    }
    return labels;
}

GrayImage ImageModel::Matte(const RgbaImage& image, std::string* error) {
    AI::Onnx::TensorView out;
    if (!Run(image, out, error)) return {};
    const auto& d = out.dims;
    if (!PlaneShape(out) || d.size() != 4 || d[0] != 1 || d[1] != 1) {
        Fail(error, "expected an opacity map [1,1,H,W]");
        return {};
    }
    GrayImage matte(static_cast<int>(d[3]), static_cast<int>(d[2]));
    for (size_t i = 0; i < matte.pixels.size(); ++i) {
        matte.pixels[i] = static_cast<uint8_t>(std::clamp(out.data[i], 0.f, 1.f) * 255 + 0.5f);
    }
    if (image.width == matte.width && image.height == matte.height) return matte;
    return ResizeBilinear(matte, image.width, image.height);
}

FloatImage ImageModel::Depth(const RgbaImage& image, std::string* error) {
    AI::Onnx::TensorView out;
    if (!Run(image, out, error)) return {};
    const auto& d = out.dims;
    if (!PlaneShape(out) || !std::all_of(d.begin(), d.end() - 2, [](auto n) { return n == 1; })) {
        Fail(error, "expected one depth plane");
        return {};
    }
    FloatImage map(static_cast<int>(d.back()), static_cast<int>(d[d.size() - 2]));
    std::copy_n(out.data, map.pixels.size(), map.pixels.begin());
    return map;
}

std::vector<float> ImageModel::Embed(const RgbaImage& image, std::string* error) {
    auto result = EmbedBatch({&image, 1}, 1, error);
    if (result.empty()) return {};
    return std::move(result.front());
}

std::vector<std::vector<float>> ImageModel::EmbedBatch(std::span<const RgbaImage> images,
                                                       size_t batch_size, std::string* error) {
    if (error) error->clear();
    if (!session_.IsLoaded() || !batch_size || batch_size > 256) {
        Fail(error, "expected a loaded encoder and batch size 1 to 256");
        return {};
    }
    if (session_.InputDims(0)[0] == 1 || !width_ || !height_) batch_size = 1;
    std::vector<std::vector<float>> result;
    result.reserve(images.size());
    while (!images.empty()) {
        const size_t n = std::min(batch_size, images.size());
        AI::Onnx::TensorView out;
        if (!RunBatch(images.first(n), out, error, options_.center_crop)) return {};
        const auto& d = out.dims;
        if (!((n == 1 && d.size() == 1) || (d.size() == 2 && d[0] == int64_t(n))) ||
            d.back() <= 0 || d.back() > 65536 || (!result.empty() && result[0].size() != size_t(d.back()))) {
            Fail(error, "expected image embeddings [batch,D]");
            return {};
        }
        for (size_t i = 0; i < n; ++i) {
            const auto* start = out.data + i * d.back();
            auto& row = result.emplace_back(start, start + d.back());
            const double norm = Norm(row);
            if (!norm) {
                Fail(error, "zero embedding");
                return {};
            }
            for (float& v : row) v = static_cast<float>(v / norm);
        }
        images = images.subspan(n);
    }
    return result;
}

std::vector<ImageMatch> SearchImages(std::span<const float> query,
                                     std::span<const std::vector<float>> gallery, size_t limit) {
    std::vector<ImageMatch> matches;
    const auto better = [](const ImageMatch& a, const ImageMatch& b) {
        return a.similarity == b.similarity ? a.index < b.index : a.similarity > b.similarity;
    };
    const double q = Norm(query);
    if (!q || !limit) return {};
    // Keep just the requested top K, with the worst retained match at the root.
    matches.reserve(std::min(limit, gallery.size()));
    for (size_t i = 0; i < gallery.size(); ++i) {
        const auto& entry = gallery[i];
        if (entry.size() != query.size()) continue;
        const double n = Norm(entry);
        if (!n) continue;
        double dot = 0;
        for (size_t j = 0; j < query.size(); ++j) dot += static_cast<double>(query[j]) * entry[j];
        const ImageMatch item{i, static_cast<float>(std::clamp(dot / (q * n), -1.0, 1.0))};
        if (matches.size() == limit) {
            if (!better(item, matches.front())) continue;
            std::pop_heap(matches.begin(), matches.end(), better);
            matches.pop_back();
        }
        matches.push_back(item);
        std::push_heap(matches.begin(), matches.end(), better);
    }
    std::sort_heap(matches.begin(), matches.end(), better);
    return matches;
}

}  // namespace XER::MVE
