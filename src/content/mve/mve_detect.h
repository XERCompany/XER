#pragma once

// Object detection for MVE via ONNX models (YOLOv8-family layout).
//
// The heavy lifting (the network itself) is the one place MVE uses external
// AI runtimes — through the engine's Onnx session abstraction. Everything
// around it is hand-written: letterbox preprocessing, output transpose,
// cx/cy/w/h decode, confidence filtering, class-aware NMS.
//
// Model contract: input [1,3,S,S] float32 RGB normalized to [0,1], output
// [1, 4+num_classes, anchors] (YOLOv8 layout, no separate objectness).

#include "mve_image.h"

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
};

struct DetectorOptions {
    float confidence_threshold = 0.35f;
    float nms_iou_threshold = 0.45f;
    int input_size = 640;     // model square edge; probed when 0
    int max_detections = 100;
};

class ObjectDetector {
public:
    ObjectDetector();
    ~ObjectDetector();
    ObjectDetector(const ObjectDetector&) = delete;
    ObjectDetector& operator=(const ObjectDetector&) = delete;

    // Load an ONNX model through the first available AI backend.
    bool Load(const std::string& model_path, std::string* error_out = nullptr);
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

}  // namespace XER::MVE
