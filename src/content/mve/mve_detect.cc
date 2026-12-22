#include "mve_detect.h"

#include "../ai/onnx_session/onnx_session.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace XER::MVE {

LetterboxInfo LetterboxRgb(const RgbaImage& image, int size) {
    LetterboxInfo info;
    if (!image.Valid() || size <= 0 || size > 4096) return info;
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

void ObjectTracker::Reset() {
    tracks_.clear();
    width_ = height_ = 0;
}

void ObjectTracker::Update(std::vector<Detection>& objects, int width, int height) {
    constexpr size_t capacity = 256;
    constexpr int max_missed = 3;
    for (auto& box : objects) box.track_id = box.track_hits = 0;
    if (width != width_ || height != height_) Reset();
    if (width <= 0 || height <= 0) return;
    width_ = width;
    height_ = height;

    struct Pair { size_t track, detection; float overlap; };
    std::vector<Pair> pairs;
    const size_t count = std::min(capacity, objects.size());
    for (size_t t = 0; t < tracks_.size(); ++t) {
        const Track& track = tracks_[t];
        Detection predicted = track.box;
        const float dt = static_cast<float>(1 + track.missed);
        predicted.x0 += dt * track.dx;
        predicted.x1 += dt * track.dx;
        predicted.y0 += dt * track.dy;
        predicted.y1 += dt * track.dy;
        for (size_t i = 0; i < count; ++i) {
            if (objects[i].class_id != predicted.class_id) continue;
            const float overlap = IoU(predicted, objects[i]);
            if (overlap >= 0.3f) pairs.push_back({t, i, overlap});
        }
    }
    // Resolve competing matches by overlap first, preserving input order on ties.
    std::stable_sort(pairs.begin(), pairs.end(), [](const Pair& a, const Pair& b) {
        return a.overlap > b.overlap;
    });
    std::vector<bool> matched(tracks_.size());
    std::vector<Track> next;
    next.reserve(std::min(capacity, count + tracks_.size()));
    for (const auto& pair : pairs) {
        Detection& box = objects[pair.detection];
        if (matched[pair.track] || box.track_id) continue;
        matched[pair.track] = true;
        const Track& last = tracks_[pair.track];
        const float dt = static_cast<float>(1 + last.missed);
        const float dx = ((box.x0 - last.box.x0) + (box.x1 - last.box.x1)) / (2 * dt);
        const float dy = ((box.y0 - last.box.y0) + (box.y1 - last.box.y1)) / (2 * dt);
        box.track_id = last.box.track_id;
        box.track_hits = last.box.track_hits + 1;
        next.push_back({box, dx, dy});
    }
    for (size_t i = 0; i < count; ++i) {
        auto& box = objects[i];
        if (box.track_id) continue;
        box.track_id = next_id_++;
        box.track_hits = 1;
        next.push_back({box});
    }
    for (size_t t = 0; t < tracks_.size() && next.size() < capacity; ++t) {
        if (matched[t] || tracks_[t].missed >= max_missed) continue;
        ++tracks_[t].missed;
        next.push_back(std::move(tracks_[t]));
    }
    tracks_ = std::move(next);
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

const ProviderReport& ObjectDetector::Providers() const {
    return impl_->session.Providers();
}

bool ObjectDetector::Load(const std::string& model_path, std::string* error_out,
                          const InferenceOptions& options) {
    impl_->backend.clear();
    if (!impl_->session.LoadWithOptions(model_path, options, error_out)) {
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
    if (error_out) error_out->clear();
    int size = options.input_size;
    if (size == 0) {
        const auto dims = impl_->session.InputDims(0);
        if (dims.size() == 4 && dims[2] > 0 && dims[3] > 0) {
            if (dims[2] != dims[3] || dims[2] > 4096) {
                if (error_out) *error_out = "expected a square detector input up to 4096";
                return {};
            }
            size = static_cast<int>(dims[2]);
        } else {
            size = 640;
        }
    }
    const LetterboxInfo lb = LetterboxRgb(image, size);
    if (lb.tensor.empty()) {
        if (error_out) *error_out = "invalid detector image or input size";
        return {};
    }

    AI::Onnx::Input input;
    input.name = impl_->session.InputNames().empty() ? std::string() : impl_->session.InputNames()[0];
    input.dims = {1, 3, size, size};
    input.data = lb.tensor.data();

    std::vector<AI::Onnx::TensorView> outs;
    if (!impl_->session.Run({input}, &outs, error_out)) {
        return empty;
    }
    if (outs.empty()) {
        if (error_out) {
            *error_out = "missing detection output";
        }
        return empty;
    }
    return DecodeDetections(outs[0], lb, image.width, image.height, options, error_out);
}

std::vector<Detection> DecodeDetections(const AI::Onnx::TensorView& out, const LetterboxInfo& box,
                                        int width, int height, const DetectorOptions& options,
                                        std::string* error_out) {
    if (error_out) error_out->clear();
    // End-to-end exports such as YOLOv9 may omit the batch axis after
    // non-maximum suppression. Only infer this for unbatched six-column data.
    const bool unbatched = out.dims.size() == 2 && out.dims[0] >= 0 && out.dims[1] == 6 &&
        (options.layout == DetectionLayout::ChannelsFirst || options.layout == DetectionLayout::Xyxy);
    const bool batched = out.dims.size() == 3 && out.dims[0] == 1 && out.dims[1] >= 0 && out.dims[2] >= 0;
    if ((!unbatched && !batched) ||
        width <= 0 || height <= 0 || !(box.scale > 0) || !std::isfinite(box.scale) ||
        !std::isfinite(box.pad_x) || !std::isfinite(box.pad_y) ||
        !(options.confidence_threshold >= 0 && options.confidence_threshold <= 1) ||
        !(options.nms_iou_threshold >= 0 && options.nms_iou_threshold <= 1) ||
        options.max_detections < 0) {
        if (error_out) *error_out = "invalid detection shape, geometry or thresholds";
        return {};
    }
    const bool transposed = !unbatched && options.layout == DetectionLayout::ChannelsFirst;
    const bool xyxy = unbatched || options.layout == DetectionLayout::Xyxy;
    const bool objectness = options.layout == DetectionLayout::Objectness;
    const int64_t channels = unbatched ? 6 : out.dims[transposed ? 1 : 2];
    const int64_t anchors = unbatched ? out.dims[0] : out.dims[transposed ? 2 : 1];
    const int offset = objectness ? 5 : 4;
    if (channels <= offset || channels > 65536 || anchors > 1000000 ||
        (xyxy && channels != 6) || (anchors && !out.data) || channels * anchors > 100000000) {
        if (error_out) *error_out = "incompatible detection layout or output size";
        return {};
    }
    if (options.max_detections == 0) return {};
    std::vector<Detection> candidates;
    for (int64_t a = 0; a < anchors; ++a) {
        auto value = [&](int c) { return out.data[transposed ? c * anchors + a : a * channels + c]; };
        Detection det;
        det.source_index = static_cast<size_t>(a);
        if (xyxy) {
            const float id = value(5);
            if (!(id >= 0 && id < 65536) || std::floor(id) != id) continue;
            det.class_id = static_cast<int>(id);
            det.confidence = value(4);
        } else {
            const float object = objectness ? value(4) : 1.0f;
            if (!std::isfinite(object) || object < options.confidence_threshold || object > 1) continue;
            for (int c = offset; c < channels; ++c) {
                const float p = value(c);
                if (p <= 1 && object * p > det.confidence) {
                    det.confidence = object * p;
                    det.class_id = c - offset;
                }
            }
        }
        if (!(det.confidence >= options.confidence_threshold && det.confidence <= 1)) continue;
        const float x = value(0), y = value(1), w = value(2), h = value(3);
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(w) || !std::isfinite(h)) continue;
        auto map_x = [&](float v) { return std::clamp((v - box.pad_x) / box.scale, 0.0f, float(width)); };
        auto map_y = [&](float v) { return std::clamp((v - box.pad_y) / box.scale, 0.0f, float(height)); };
        det.x0 = map_x(xyxy ? x : x - w / 2);
        det.y0 = map_y(xyxy ? y : y - h / 2);
        det.x1 = map_x(xyxy ? w : x + w / 2);
        det.y1 = map_y(xyxy ? h : y + h / 2);
        if (det.x1 <= det.x0 || det.y1 <= det.y0) continue;
        if (options.labels.empty()) det.label = ObjectDetector::CocoLabel(det.class_id);
        else if (static_cast<size_t>(det.class_id) < options.labels.size()) det.label = options.labels[det.class_id];
        else det.label = "unknown";
        candidates.push_back(std::move(det));
    }
    return Nms(std::move(candidates), options.nms_iou_threshold, static_cast<size_t>(options.max_detections));
}

}  // namespace XER::MVE
