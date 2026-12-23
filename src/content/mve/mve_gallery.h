#pragma once

#include "mve_analysis.h"
#include "mve_clip.h"

#include <array>
#include <optional>

namespace XER::MVE {

struct PhotoFeatures {
    uint64_t hash = 0, center_hash = 0;
    std::array<uint8_t, 3> rgb{};
    bool valid = false;
};

// Low-frequency DCT signatures of the full image and its central 75%.
PhotoFeatures DescribePhoto(const RgbaImage& image);

#ifdef XER_MVE_HAS_GALLERY
struct GalleryPhoto {
    std::string id;
    std::vector<float> embedding;
    std::string ocr, objects, metadata, place;
    int64_t captured_at = 0;  // Unix seconds, zero when unknown
    PhotoFeatures features;
};

struct GalleryQuery {
    std::vector<float> embedding;
    std::string text, object, place;
    std::optional<std::array<uint8_t, 3>> color;
    std::optional<int64_t> from, until;  // inclusive, exclusive
    size_t limit = 10;
    bool exact = false;
};

struct GalleryHit {
    std::string id;
    float score = 0;
    float cosine = 0;
};

struct DuplicateMatch {
    std::string id;
    int hash_distance = 64;
    float cosine = 0;
};

struct PhotoAlbum {
    std::string name;
    std::vector<std::string> ids;
};

// One writer and one embedding space per file. Use from one thread.
// SQLite is authoritative. The optional HNSW graph is a disposable cache.
class PhotoGallery {
public:
    static std::unique_ptr<PhotoGallery> Open(const std::string& path, const std::string& checkpoint,
                                              size_t dimension, std::string* error = nullptr);
    ~PhotoGallery();
    size_t Size() const;
    const GalleryPhoto* Find(const std::string& id) const; // borrowed until next write
    bool Upsert(std::span<const GalleryPhoto> photos, std::string* error = nullptr);
    bool IndexImage(ClipSearch& clip, GalleryPhoto photo, const RgbaImage& image,
                    const VisionAnalysis& analysis, std::string* error = nullptr);
    bool Remove(const std::string& id, std::string* error = nullptr);
    bool BuildIndex(std::string* error = nullptr);
    std::vector<GalleryHit> Search(const GalleryQuery& query, std::string* error = nullptr);
    std::vector<DuplicateMatch> Duplicates(const std::string& id, int max_bits = 6,
                                            float min_cosine = 0.985f) const;
    std::vector<PhotoAlbum> Albums(int64_t event_gap_seconds = 7200, float min_cosine = 0.92f);
private:
    PhotoGallery();
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
#endif

}  // namespace XER::MVE
