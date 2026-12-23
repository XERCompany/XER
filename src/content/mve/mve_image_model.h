#pragma once

#include "mve_image.h"
#include "mve_inference.h"

#include <array>

namespace XER::MVE {

struct ImageModelOptions {
    // Input is RGB in NCHW order, normalized as (channel / 255 - mean) / stddev.
    std::array<float, 3> mean = {0, 0, 0};
    std::array<float, 3> stddev = {1, 1, 1};
    std::string output;  // empty selects the first floating-point output
    // Target size for dynamic input axes. Zero uses the source or tile size.
    // Fixed model dimensions always take precedence.
    int dynamic_width = 0, dynamic_height = 0;
    // Embed() only. Preserve aspect ratio by sampling the centered
    // rectangle that fits the input shape. Segmentation needs the full frame.
    bool center_crop = false;
};

// One local, single-input ONNX model per task. Call only the method matching
// the model's output contract. Returned results own their storage.
class ImageModel {
public:
    bool Load(const std::string& path, const InferenceOptions& inference = {},
              const ImageModelOptions& options = {}, std::string* error = nullptr);
    const ProviderReport& Providers() const { return session_.Providers(); }

    // RGB [1,3,H,W] in [0,1], uniform integer scale 1-4. Process large
    // photos in tiles. Each internal edge discards a context margin.
    RgbaImage Enhance(const RgbaImage& image, std::string* error = nullptr,
                      int tile_size = 512, int margin = 16);

    // [1,1,H,W] scores become a 0/255 mask. [1,C,H,W] returns the index
    // of the winning class (0..255). Both map back to input coordinates.
    GrayImage Segment(const RgbaImage& image, std::string* error = nullptr, float threshold = 0.5f);

    // Single-channel [1,1,H,W] opacity in [0,1]. Returns an 8-bit matte
    // at the original resolution with bilinear interpolation at boundaries.
    GrayImage Matte(const RgbaImage& image, std::string* error = nullptr);

    // [H,W], [1,H,W] or [1,1,H,W]. Preserve the model's resolution and
    // raw scale. Relative depth values are not calibrated distances.
    FloatImage Depth(const RgbaImage& image, std::string* error = nullptr);

    // [1,D] or [D] -> unit-length descriptor for cosine similarity search.
    std::vector<float> Embed(const RgbaImage& image, std::string* error = nullptr);
    // Dynamic batch models run in bounded chunks. Fixed batch-one models
    // keep the same result order by processing one image at a time.
    std::vector<std::vector<float>> EmbedBatch(std::span<const RgbaImage> images,
                                              size_t batch_size = 8, std::string* error = nullptr);

private:
    // The captioner consumes a borrowed feature tensor while the encoder
    // remains idle. Keep the general-purpose public results owning.
    friend class ImageCaptioner;
    friend class VisionEngine;
    bool Run(const RgbaImage& image, AI::Onnx::TensorView& output, std::string* error,
             bool center_crop = false);
    bool RunBatch(std::span<const RgbaImage> images, AI::Onnx::TensorView& output,
                  std::string* error, bool center_crop);
    std::vector<float> input_buffer_;
    AI::Onnx::Session session_;
    ImageModelOptions options_;
    int width_ = 0, height_ = 0;
};

struct ImageMatch {
    size_t index;
    float similarity;
};

// Rank descriptors from the same embedding model. Invalid entries are skipped.
std::vector<ImageMatch> SearchImages(std::span<const float> query,
                                     std::span<const std::vector<float>> gallery, size_t limit = 5);

}  // namespace XER::MVE
