#pragma once

#include "mve_engine.h"

#include <optional>

namespace XER::MVE {

struct CctvOptions {
    InferenceOptions inference;
    std::string detector_path;    // empty disables object detection
    std::string nsfw_path;        // empty explicitly disables filtering
    float nsfw_threshold = 0.5f;
    float motion_threshold = 0.03f;  // fraction of changed luma samples
};

struct CctvFrame {
    uint64_t sequence = 0;
    RgbaImage image;  // absent when blocked or when processing failed
    std::vector<Detection> objects;
    std::optional<NsfwResult> moderation;
    float changed_fraction = 0;
    bool motion = false;
    double processing_ms = 0;
    std::string error;
};

struct CctvSnapshot {
    uint64_t submitted = 0, dropped = 0, processed = 0, blocked = 0, failures = 0;
    std::shared_ptr<const CctvFrame> latest;
};

// One worker and at most one waiting frame per stream. Producers never
// queue behind inference. Each result owns its pixels and its metadata.
class CctvStream {
public:
    // Loads requested models on the inference worker before returning.
    static std::unique_ptr<CctvStream> Open(CctvOptions options, std::string* error = nullptr);
    ~CctvStream();
    bool Submit(RgbaImage image);
    CctvSnapshot Snapshot() const;
    const ModelProviders& Providers() const;
    // Drain the last accepted frame and join the worker. Safe to repeat.
    void Stop();

private:
    CctvStream();
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace XER::MVE
