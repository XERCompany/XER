#pragma once

// Face analysis pipelines for MVE: detection (SCRFD layout), dense mesh
// (MediaPipe face-mesh layout), age estimation, and multi-frame tracking.
//
// All neural inference goes through the engine's ONNX session abstraction;
// anchor decoding, ROI geometry, coordinate mapping and tracking are
// hand-written.

#include "mve_face_template.h"
#include "mve_detect.h"
#include "mve_image.h"
#include "mve_inference.h"

#include <memory>
#include <string>
#include <vector>

namespace XER::MVE {

struct FaceBox {
    float x0 = 0.0f;
    float y0 = 0.0f;
    float x1 = 0.0f;
    float y1 = 0.0f;
    float confidence = 0.0f;
    // 5-point landmarks (eyes, nose, mouth corners) in image coordinates.
    float landmarks[5][2]{};
};

// Decode grouped or interleaved stride-8/16/32 outputs of a single
// SCRFD inference. Keypoints remain associated with the winning box.
std::vector<FaceBox> DecodeScrfd(std::span<const AI::Onnx::TensorView> outputs,
                                 const LetterboxInfo& box, int width, int height,
                                 float confidence_threshold = 0.5f, std::string* error_out = nullptr);

// SCRFD-family detector: input [1,3,S,S] normalized RGB, outputs per-stride
// score/bbox/(optional)kps tensors. Supports the common 9-tensor export
// (3 strides x scores/bboxes/kps) and the 6-tensor no-kps variant.
class FaceDetector {
public:
    FaceDetector();
    ~FaceDetector();
    FaceDetector(const FaceDetector&) = delete;

    bool Load(const std::string& model_path, std::string* error_out = nullptr,
              const InferenceOptions& options = {});
    const ProviderReport& Providers() const;
    bool IsLoaded() const;
    std::vector<FaceBox> Detect(const RgbaImage& image, float confidence_threshold = 0.5f,
                                std::string* error_out = nullptr);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

struct FaceMeshResult {
    std::vector<FaceLandmark> landmarks;  // image coordinates, z relative
    bool valid = false;
};

// MediaPipe face-mesh layout: input [1,3,192,192] RGB normalized crop,
// output 468x3 landmarks in crop coordinates. The ROI is derived from the
// detector box with the standard MediaPipe expansion.
class FaceMesh {
public:
    FaceMesh();
    ~FaceMesh();
    FaceMesh(const FaceMesh&) = delete;

    bool Load(const std::string& model_path, std::string* error_out = nullptr,
              const InferenceOptions& options = {});
    const ProviderReport& Providers() const;
    bool IsLoaded() const;
    FaceMeshResult Extract(const RgbaImage& image, const FaceBox& face, std::string* error_out = nullptr);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Age estimation: input [1,3,224,224] ImageNet-normalized RGB crop, output
// either a scalar regression or a 101-bin distribution (expected value used).
class AgeEstimator {
public:
    AgeEstimator();
    ~AgeEstimator();
    AgeEstimator(const AgeEstimator&) = delete;

    bool Load(const std::string& model_path, std::string* error_out = nullptr,
              const InferenceOptions& options = {});
    const ProviderReport& Providers() const;
    bool IsLoaded() const;
    // Returns -1 on failure.
    float EstimateAge(const RgbaImage& image, const FaceBox& face, std::string* error_out = nullptr);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Simple IoU+centroid tracker: matches mesh landmarks across frames so the
// UI can draw stable masks without re-running detection every frame.
struct TrackedFace {
    int id = 0;
    FaceBox box;
    int frames_since_seen = 0;
    float velocity_x = 0.0f;
    float velocity_y = 0.0f;
};

class FaceTracker {
public:
    // Match new detections to existing tracks; returns active tracks.
    std::vector<TrackedFace>& Update(const std::vector<FaceBox>& detections);
    const std::vector<TrackedFace>& Tracks() const { return tracks_; }
    void Reset() { tracks_.clear(); next_id_ = 1; }

private:
    std::vector<TrackedFace> tracks_;
    int next_id_ = 1;
};

}  // namespace XER::MVE
