#pragma once

// Object detection for MVE via ONNX models.
//
// The heavy lifting (the network itself) is the one place MVE uses external
// AI runtimes — through the engine's Onnx session abstraction. Everything
// around it is hand-written: letterbox preprocessing, output transpose,
// cx/cy/w/h decode, confidence filtering, class-aware NMS.
//
// Model input [1,3,S,S] float32 RGB normalized to [0,1].

#include "mve_image.h"
#include "mve_inference.h"

#include <memory>
#include <string>
#include <vector>

namespace XER::MVE {

struct Detection {
    int class_id = 0;
    float confidence = 0.0f;
    float x0 = 0.0f;  // image coordinates
    float y0 = 0.0f;
    float x1 = 0.0f;
    float y1 = 0.0f;
    std::string label;  // COCO name when known
    size_t source_index = 0;  // associates NMS output with per-box data
    uint64_t track_id = 0;    // nonzero when associated with a live object
    uint64_t track_hits = 0;  // number of observed frames, excluding gaps
};

// Per-stream tracker for confidence-ordered NMS results. Matches by class and
// predicted overlap. Only observed boxes are returned, in the original order.
class ObjectTracker {
public:
    void Update(std::vector<Detection>& objects, int width, int height);
    void Reset();

private:
    struct Track {
        Detection box;
        float dx = 0, dy = 0;
        int missed = 0;
    };
    std::vector<Track> tracks_;
    uint64_t next_id_ = 1;
    int width_ = 0, height_ = 0;
};

// Explicit selection avoids ambiguous single-class vs. end-to-end tensors.
enum class DetectionLayout {
    ChannelsFirst,  // [1, 4+C, N] cx, cy, w, h, classes (YOLOv8)
    Rows,           // [1, N, 4+C] transposed YOLOv8
    Objectness,     // [1, N, 5+C] cx, cy, w, h, objectness, classes (YOLOv5)
    Xyxy,           // [1, N, 6] x0, y0, x1, y1, score, class (end-to-end)
};

struct DetectorOptions {
    float confidence_threshold = 0.35f;
    float nms_iou_threshold = 0.45f;
    int input_size = 0;       // model square edge; probed when 0
    int max_detections = 100;
    DetectionLayout layout = DetectionLayout::ChannelsFirst;
    std::vector<std::string> labels;  // empty uses COCO
};

class ObjectDetector {
public:
    ObjectDetector();
    ~ObjectDetector();
    ObjectDetector(const ObjectDetector&) = delete;
    ObjectDetector& operator=(const ObjectDetector&) = delete;

    // Load an ONNX model through the first available AI backend.
    bool Load(const std::string& model_path, std::string* error_out = nullptr,
              const InferenceOptions& options = {});
    const ProviderReport& Providers() const;
    bool IsLoaded() const;
    std::string BackendId() const;

    // Detect objects in an RGBA image. Empty vector (with error cleared)
    // when nothing passes the thresholds.
    std::vector<Detection> Detect(const RgbaImage& image, const DetectorOptions& options = {},
                                  std::string* error_out = nullptr);

    // COCO class names for label lookup (80 classes).
    static const char* CocoLabel(int class_id);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Class-aware non-maximum suppression, exposed for reuse by face detection.
std::vector<Detection> Nms(std::vector<Detection> detections, float iou_threshold, size_t max_keep);

// Letterbox resize into a square float tensor (RGB, [0,1], NCHW). Returns
// scale and padding for coordinate mapping.
struct LetterboxInfo {
    std::vector<float> tensor;
    float scale = 1.0f;
    float pad_x = 0.0f;
    float pad_y = 0.0f;
    int size = 0;
};
LetterboxInfo LetterboxRgb(const RgbaImage& image, int size);

// Decode the borrowed output of an XER ONNX session. Coordinates in the
// tensor are in model-input pixels. Results use the original image space.
std::vector<Detection> DecodeDetections(const AI::Onnx::TensorView& output, const LetterboxInfo& box,
                                        int width, int height, const DetectorOptions& options = {},
                                        std::string* error_out = nullptr);

}  // namespace XER::MVE
