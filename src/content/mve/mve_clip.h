#pragma once

#include "mve_image.h"
#include "mve_inference.h"

#include <memory>
#include <span>
#include <string_view>

namespace XER::MVE {

struct ClipModelFiles {
    // Use two projected encoders and the matching tokenizer from one checkpoint.
    std::string vision, text, vocabulary, merges;
};

struct ClipMatch {
    std::string name;       // application image ID or the original label prompt
    float similarity = 0;   // cosine similarity in [-1,1], not a probability
};

// An in-memory gallery attached to one CLIP model pair. The gallery stores
// image IDs and embeddings only. Use each instance on one thread at a time.
class ClipSearch {
public:
    static std::unique_ptr<ClipSearch> Open(const ClipModelFiles& files,
        const InferenceOptions& inference = {}, std::string* error = nullptr);
    ~ClipSearch();

    const ProviderReport& VisionProvider() const;
    const ProviderReport& TextProvider() const;

    // Unit-length descriptors, also suitable for an application-owned index.
    std::vector<float> EmbedImage(const RgbaImage& image, std::string* error = nullptr);
    std::vector<std::vector<float>> EmbedImages(std::span<const RgbaImage> images,
                                               size_t batch_size = 8, std::string* error = nullptr);
    std::vector<float> EmbedText(std::string_view prompt, std::string* error = nullptr);

    // Reusing an ID replaces its embedding only after successful inference.
    bool IndexImage(const std::string& id, const RgbaImage& image, std::string* error = nullptr);
    bool RemoveImage(const std::string& id);
    void ClearImages();
    size_t ImageCount() const;

    std::vector<ClipMatch> SearchText(std::string_view prompt, size_t limit = 5,
                                      std::string* error = nullptr);
    std::vector<ClipMatch> SearchImage(const RgbaImage& image, size_t limit = 5,
                                       std::string* error = nullptr);
    // Find neighbors of a stored embedding without returning the query ID.
    std::vector<ClipMatch> SearchIndexed(const std::string& id, size_t limit = 5,
                                         std::string* error = nullptr) const;

    // Encode up to 1024 unique prompts once and reuse them across photos.
    // An empty list clears the labels. Failure preserves the previous set.
    bool SetLabels(std::span<const std::string> prompts, std::string* error = nullptr);
    std::vector<ClipMatch> Classify(const RgbaImage& image, size_t limit = 3,
                                    std::string* error = nullptr);
    // Rank a gallery entry against the cached labels without running a model.
    std::vector<ClipMatch> ClassifyIndexed(const std::string& id, size_t limit = 3,
                                           std::string* error = nullptr) const;

private:
    ClipSearch();
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace XER::MVE
