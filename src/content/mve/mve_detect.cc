#include "mve_detect.h"

#include "../ai/onnx_session/onnx_session.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace XER::MVE {

LetterboxInfo LetterboxRgb(const RgbaImage& image, int size) {
    LetterboxInfo info;
    info.size = size;
    info.tensor.assign(static_cast<size_t>(3) * size * size, 114.0f / 255.0f);
    const float scale = std::min(static_cast<float>(size) / image.width, static_cast<float>(size) / image.height);
    const int new_w = std::max(1, static_cast<int>(std::lround(image.width * scale)));
    const int new_h = std::max(1, static_cast<int>(std::lround(image.height * scale)));
    info.scale = scale;
    info.pad_x = static_cast<float>((size - new_w) / 2);
    info.pad_y = static_cast<float>((size - new_h) / 2);
    const RgbaImage resized = ResizeBilinear(image, new_w, new_h);
    const int ox = static_cast<int>(info.pad_x);
    const int oy = static_cast<int>(info.pad_y);
    for (int y = 0; y < new_h; ++y) {
        for (int x = 0; x < new_w; ++x) {
            const uint8_t* px = resized.Pixel(x, y);
            const size_t idx = static_cast<size_t>(oy + y) * size + (ox + x);
            info.tensor[idx] = px[0] / 255.0f;                         // R plane
            info.tensor[static_cast<size_t>(size) * size + idx] = px[1] / 255.0f;       // G
            info.tensor[2 * static_cast<size_t>(size) * size + idx] = px[2] / 255.0f;   // B
        }
    }
    return info;
}

static float IoU(const Detection& a, const Detection& b) {
    const float x0 = std::max(a.x0, b.x0);
    const float y0 = std::max(a.y0, b.y0);
    const float x1 = std::min(a.x1, b.x1);
    const float y1 = std::min(a.y1, b.y1);
    const float inter = std::max(0.0f, x1 - x0) * std::max(0.0f, y1 - y0);
    const float area_a = (a.x1 - a.x0) * (a.y1 - a.y0);
    const float area_b = (b.x1 - b.x0) * (b.y1 - b.y0);
    const float uni = area_a + area_b - inter;
    return uni > 0.0f ? inter / uni : 0.0f;
}

std::vector<Detection> Nms(std::vector<Detection> detections, float iou_threshold, size_t max_keep) {
    std::sort(detections.begin(), detections.end(),
              [](const Detection& a, const Detection& b) { return a.confidence > b.confidence; });
    std::vector<Detection> kept;
    std::vector<bool> suppressed(detections.size(), false);
    for (size_t i = 0; i < detections.size() && kept.size() < max_keep; ++i) {
        if (suppressed[i]) {
            continue;
        }
        kept.push_back(detections[i]);
        for (size_t j = i + 1; j < detections.size(); ++j) {
            if (suppressed[j] || detections[j].class_id != detections[i].class_id) {
                continue;
            }
            if (IoU(detections[i], detections[j]) > iou_threshold) {
                suppressed[j] = true;
            }
        }
    }
    return kept;
}

namespace {

static const char* kCoco[80] = {
    "person", "bicycle", "car", "motorcycle", "airplane", "bus", "train", "truck", "boat",
    "traffic light", "fire hydrant", "stop sign", "parking meter", "bench", "bird", "cat", "dog",
    "horse", "sheep", "cow", "elephant", "bear", "zebra", "giraffe", "backpack", "umbrella",
    "handbag", "tie", "suitcase", "frisbee", "skis", "snowboard", "sports ball", "kite",
    "baseball bat", "baseball glove", "skateboard", "surfboard", "tennis racket", "bottle",
    "wine glass", "cup", "fork", "knife", "spoon", "bowl", "banana", "apple", "sandwich",
    "orange", "broccoli", "carrot", "hot dog", "pizza", "donut", "cake", "chair", "couch",
    "potted plant", "bed", "dining table", "toilet", "tv", "laptop", "mouse", "remote",
    "keyboard", "cell phone", "microwave", "oven", "toaster", "sink", "refrigerator", "book",
    "clock", "vase", "scissors", "teddy bear", "hair drier", "toothbrush"};

}  // namespace

const char* ObjectDetector::CocoLabel(int class_id) {
    if (class_id >= 0 && class_id < 80) {
        return kCoco[class_id];
    }
    return "unknown";
}

struct ObjectDetector::Impl {
    AI::Onnx::Session session;
    std::string backend;
    bool loaded = false;
};

ObjectDetector::ObjectDetector() : impl_(std::make_unique<Impl>()) {}
ObjectDetector::~ObjectDetector() = default;

bool ObjectDetector::Load(const std::string& model_path, std::string* error_out) {
    if (!impl_->session.Load(model_path, "", error_out)) {
        impl_->loaded = false;
        return false;
    }
    impl_->backend = impl_->session.BackendId();
    impl_->loaded = true;
    return true;
}

bool ObjectDetector::IsLoaded() const {
    return impl_->loaded;
}

std::string ObjectDetector::BackendId() const {
    return impl_->backend;
}

std::vector<Detection> ObjectDetector::Detect(const RgbaImage& image, const DetectorOptions& options,
                                              std::string* error_out) {
    std::vector<Detection> empty;
    if (!impl_->loaded) {
        if (error_out) {
            *error_out = "detector not loaded";
        }
        return empty;
    }
    int size = options.input_size;
    if (size <= 0) {
        size = 640;
    }
    const LetterboxInfo lb = LetterboxRgb(image, size);

    AI::Onnx::Input input;
    input.name = impl_->session.InputNames().empty() ? std::string() : impl_->session.InputNames()[0];
    input.dims = {1, 3, size, size};
    input.data = lb.tensor.data();

    std::vector<AI::Onnx::TensorView> outs;
    if (!impl_->session.Run({input}, &outs, error_out)) {
        return empty;
    }
    if (outs.empty() || outs[0].dims.size() != 3) {
        if (error_out) {
            *error_out = "unexpected output tensor shape";
        }
        return empty;
    }
    const AI::Onnx::TensorView& out = outs[0];
    const int64_t rows = out.dims[1];   // 4 + num_classes
    const int64_t anchors = out.dims[2];
    const int num_classes = static_cast<int>(rows) - 4;
    if (num_classes <= 0) {
        if (error_out) {
            *error_out = "bad output row count";
        }
        return empty;
    }
    const float* data = out.data;

    std::vector<Detection> candidates;
    for (int64_t a = 0; a < anchors; ++a) {
        // Find best class.
        float best_score = 0.0f;
        int best_class = -1;
        for (int c = 0; c < num_classes; ++c) {
            const float score = data[static_cast<size_t>(4 + c) * anchors + a];
            if (score > best_score) {
                best_score = score;
                best_class = c;
            }
        }
        if (best_score < options.confidence_threshold) {
            continue;
        }
        const float cx = data[static_cast<size_t>(0) * anchors + a];
        const float cy = data[static_cast<size_t>(1) * anchors + a];
        const float bw = data[static_cast<size_t>(2) * anchors + a];
        const float bh = data[static_cast<size_t>(3) * anchors + a];
        // Map back through the letterbox.
        Detection det;
        det.class_id = best_class;
        det.confidence = best_score;
        det.x0 = ((cx - bw / 2.0f) - lb.pad_x) / lb.scale;
        det.y0 = ((cy - bh / 2.0f) - lb.pad_y) / lb.scale;
        det.x1 = ((cx + bw / 2.0f) - lb.pad_x) / lb.scale;
        det.y1 = ((cy + bh / 2.0f) - lb.pad_y) / lb.scale;
        det.x0 = std::clamp(det.x0, 0.0f, static_cast<float>(image.width));
        det.x1 = std::clamp(det.x1, 0.0f, static_cast<float>(image.width));
        det.y0 = std::clamp(det.y0, 0.0f, static_cast<float>(image.height));
        det.y1 = std::clamp(det.y1, 0.0f, static_cast<float>(image.height));
        det.label = CocoLabel(best_class);
        candidates.push_back(det);
    }
    return Nms(std::move(candidates), options.nms_iou_threshold, static_cast<size_t>(options.max_detections));
}

}  // namespace XER::MVE
