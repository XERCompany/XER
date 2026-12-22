#include "mve_face.h"

#include "../ai/onnx_session/onnx_session.h"
#include "mve_detect.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace XER::MVE {

namespace {

// Shared helper: run a single-input float32 session with a prepared tensor.
bool RunSingleInput(AI::Onnx::Session& session, const std::vector<float>& tensor, int64_t channels,
                    int64_t height, int64_t width, std::vector<AI::Onnx::TensorView>& outs,
                    std::string* error_out) {
    AI::Onnx::Input input;
    input.name = session.InputNames().empty() ? std::string() : session.InputNames()[0];
    input.dims = {1, channels, height, width};
    input.data = tensor.data();
    return session.Run({input}, &outs, error_out);
}

// Crop + resize + normalize a face ROI into NCHW float tensor.
std::vector<float> PrepareFaceTensor(const RgbaImage& image, float cx, float cy, float size_px,
                                     int out_size, bool imagenet_norm) {
    std::vector<float> tensor(static_cast<size_t>(3) * out_size * out_size, 0.0f);
    const float half = size_px / 2.0f;
    for (int y = 0; y < out_size; ++y) {
        for (int x = 0; x < out_size; ++x) {
            const float src_x = cx - half + (x + 0.5f) * size_px / out_size;
            const float src_y = cy - half + (y + 0.5f) * size_px / out_size;
            uint8_t px[4];
            SampleBilinearRgba(image, src_x, src_y, px);
            const size_t idx = static_cast<size_t>(y) * out_size + x;
            const size_t plane = static_cast<size_t>(out_size) * out_size;
            if (imagenet_norm) {
                static const float mean[3] = {0.485f, 0.456f, 0.406f};
                static const float stdv[3] = {0.229f, 0.224f, 0.225f};
                tensor[idx] = (px[0] / 255.0f - mean[0]) / stdv[0];
                tensor[plane + idx] = (px[1] / 255.0f - mean[1]) / stdv[1];
                tensor[2 * plane + idx] = (px[2] / 255.0f - mean[2]) / stdv[2];
            } else {
                tensor[idx] = px[0] / 255.0f;
                tensor[plane + idx] = px[1] / 255.0f;
                tensor[2 * plane + idx] = px[2] / 255.0f;
            }
        }
    }
    return tensor;
}

}  // namespace

// ---- FaceDetector -----------------------------------------------------------

struct FaceDetector::Impl {
    AI::Onnx::Session session;
    bool loaded = false;
    int input_size = 0;
};

FaceDetector::FaceDetector() : impl_(std::make_unique<Impl>()) {}
FaceDetector::~FaceDetector() = default;

const ProviderReport& FaceDetector::Providers() const {
    return impl_->session.Providers();
}

bool FaceDetector::Load(const std::string& model_path, std::string* error_out,
                        const InferenceOptions& options) {
    impl_->loaded = false;
    if (!impl_->session.LoadWithOptions(model_path, options, error_out)) {
        return false;
    }
    impl_->loaded = true;
    impl_->input_size = AI::Onnx::ProbeInputSquare(model_path);
    if (impl_->input_size <= 0) {
        impl_->input_size = 640;
    }
    return true;
}

bool FaceDetector::IsLoaded() const {
    return impl_->loaded;
}

std::vector<FaceBox> FaceDetector::Detect(const RgbaImage& image, float confidence_threshold,
                                          std::string* error_out) {
    std::vector<FaceBox> empty;
    if (!impl_->loaded) {
        if (error_out) {
            *error_out = "face detector not loaded";
        }
        return empty;
    }
    const int size = impl_->input_size;
    auto lb = LetterboxRgb(image, size);
    if (lb.tensor.empty()) {
        if (error_out) *error_out = "invalid SCRFD input";
        return {};
    }
    // Standard SCRFD exports use (RGB - 127.5) / 128.
    for (auto& v : lb.tensor) v = (v * 255 - 127.5f) / 128;
    std::vector<AI::Onnx::TensorView> outs;
    if (!RunSingleInput(impl_->session, lb.tensor, 3, size, size, outs, error_out)) {
        return empty;
    }

    return DecodeScrfd(outs, lb, image.width, image.height, confidence_threshold, error_out);
}

std::vector<FaceBox> DecodeScrfd(std::span<const AI::Onnx::TensorView> outputs,
                                 const LetterboxInfo& box, int width, int height,
                                 float confidence_threshold, std::string* error_out) {
    if (error_out) error_out->clear();
    if ((outputs.size() != 6 && outputs.size() != 9) || box.size < 32 || box.size > 4096 ||
        box.size % 32 || !(box.scale > 0) || !std::isfinite(box.scale) || width <= 0 || height <= 0) {
        if (error_out) *error_out = "invalid SCRFD outputs or letterbox";
        return {};
    }
    const size_t groups = outputs.size() / 3;  // scores, boxes, optional keypoints
    // Some exports group outputs by type, others by stride. Check all sizes
    // before indexing any tensor, including [N,1] and [1,N,1] scores.
    auto index = [&](bool grouped, size_t s, size_t field) {
        return grouped ? 3 * field + s : groups * s + field;
    };
    auto matches = [&](bool grouped) {
        for (size_t s = 0; s < 3; ++s) {
            const int edge = box.size / (8 << s);
            const size_t cells = static_cast<size_t>(edge) * edge;
            const size_t count = outputs[index(grouped, s, 0)].ElementCount();
            if (count != cells && count != cells * 2) return false;
            for (size_t field = 0; field < groups; ++field) {
                const auto& tensor = outputs[index(grouped, s, field)];
                const size_t components = field == 0 ? 1 : field == 1 ? 4 : 10;
                if (!tensor.data || tensor.ElementCount() != count * components) return false;
            }
        }
        return true;
    };
    const bool grouped = matches(true);
    if (!grouped && !matches(false)) {
        if (error_out) *error_out = "incompatible SCRFD anchor counts";
        return {};
    }
    std::vector<Detection> boxes;
    std::vector<FaceBox> candidates;
    for (size_t s = 0; s < 3; ++s) {
        const auto& scores = outputs[index(grouped, s, 0)];
        const auto& bboxes = outputs[index(grouped, s, 1)];
        const int stride = 8 << s;
        const size_t edge = box.size / stride;
        const size_t count = scores.ElementCount();
        const size_t anchors = count / (edge * edge);
        for (size_t a = 0; a < count; ++a) {
            const float score = scores.data[a];
            if (!(score >= confidence_threshold && score <= 1)) continue;
            const float cx = static_cast<float>((a / anchors) % edge) * stride;
            const float cy = static_cast<float>((a / anchors) / edge) * stride;
            auto x = [&](float offset) { return std::clamp((cx + offset * stride - box.pad_x) / box.scale,
                                                          0.0f, static_cast<float>(width)); };
            auto y = [&](float offset) { return std::clamp((cy + offset * stride - box.pad_y) / box.scale,
                                                          0.0f, static_cast<float>(height)); };
            const float* distances = bboxes.data + a * 4;
            FaceBox face;
            face.confidence = score;
            face.x0 = x(-distances[0]);
            face.y0 = y(-distances[1]);
            face.x1 = x(distances[2]);
            face.y1 = y(distances[3]);
            if (!(face.x1 > face.x0 && face.y1 > face.y0)) continue;
            if (groups == 3) {
                const float* points = outputs[index(grouped, s, 2)].data + a * 10;
                for (int j = 0; j < 5; ++j) {
                    face.landmarks[j][0] = x(points[2 * j]);
                    face.landmarks[j][1] = y(points[2 * j + 1]);
                }
            }
            boxes.push_back({0, score, face.x0, face.y0, face.x1, face.y1, {}, candidates.size()});
            candidates.push_back(face);
        }
    }
    std::vector<FaceBox> faces;
    for (const auto& box_hit : Nms(std::move(boxes), 0.4f, 32)) {
        faces.push_back(candidates[box_hit.source_index]);
    }
    return faces;
}

// ---- FaceMesh ---------------------------------------------------------------

struct FaceMesh::Impl {
    AI::Onnx::Session session;
    bool loaded = false;
};

FaceMesh::FaceMesh() : impl_(std::make_unique<Impl>()) {}
FaceMesh::~FaceMesh() = default;

const ProviderReport& FaceMesh::Providers() const {
    return impl_->session.Providers();
}

bool FaceMesh::Load(const std::string& model_path, std::string* error_out,
                    const InferenceOptions& options) {
    impl_->loaded = false;
    if (!impl_->session.LoadWithOptions(model_path, options, error_out)) {
        return false;
    }
    impl_->loaded = true;
    return true;
}

bool FaceMesh::IsLoaded() const {
    return impl_->loaded;
}

FaceMeshResult FaceMesh::Extract(const RgbaImage& image, const FaceBox& face, std::string* error_out) {
    FaceMeshResult result;
    if (!impl_->loaded) {
        if (error_out) {
            *error_out = "face mesh not loaded";
        }
        return result;
    }
    // MediaPipe ROI recipe: expand the box to a square with margin, center on
    // the box center shifted slightly down (faces are not centered in boxes).
    const float bw = face.x1 - face.x0;
    const float bh = face.y1 - face.y0;
    const float side = std::max(bw, bh) * 1.5f;
    const float cx = (face.x0 + face.x1) / 2.0f;
    const float cy = (face.y0 + face.y1) / 2.0f + bh * 0.06f;

    constexpr int kSize = 192;
    const std::vector<float> tensor = PrepareFaceTensor(image, cx, cy, side, kSize, false);
    std::vector<AI::Onnx::TensorView> outs;
    if (!RunSingleInput(impl_->session, tensor, 3, kSize, kSize, outs, error_out)) {
        return result;
    }
    if (outs.empty()) {
        if (error_out) {
            *error_out = "no mesh output";
        }
        return result;
    }
    const AI::Onnx::TensorView& mesh = outs[0];
    // Output is [1, 468, 3] or flat [1404] or [1, 1404].
    int64_t total = 1;
    for (int64_t d : mesh.dims) {
        total *= d;
    }
    if (!mesh.data || total == 0) {
        if (error_out) *error_out = "empty mesh output";
        return result;
    }
    if (total % 3 != 0) {
        if (error_out) {
            *error_out = "mesh output not divisible by 3";
        }
        return result;
    }
    const int count = static_cast<int>(total / 3);
    result.landmarks.resize(static_cast<size_t>(count));
    const float half = side / 2.0f;
    for (int i = 0; i < count; ++i) {
        // Model outputs crop-relative coordinates in [0,192] pixel space.
        const float lx = mesh.data[i * 3 + 0] / kSize * side + (cx - half);
        const float ly = mesh.data[i * 3 + 1] / kSize * side + (cy - half);
        const float lz = mesh.data[i * 3 + 2];
        result.landmarks[static_cast<size_t>(i)] = {lx, ly, lz};
    }
    result.valid = true;
    return result;
}

// ---- AgeEstimator -------------------------------------------------------------

struct AgeEstimator::Impl {
    AI::Onnx::Session session;
    bool loaded = false;
};

AgeEstimator::AgeEstimator() : impl_(std::make_unique<Impl>()) {}
AgeEstimator::~AgeEstimator() = default;

const ProviderReport& AgeEstimator::Providers() const {
    return impl_->session.Providers();
}

bool AgeEstimator::Load(const std::string& model_path, std::string* error_out,
                        const InferenceOptions& options) {
    impl_->loaded = false;
    if (!impl_->session.LoadWithOptions(model_path, options, error_out)) {
        return false;
    }
    impl_->loaded = true;
    return true;
}

bool AgeEstimator::IsLoaded() const {
    return impl_->loaded;
}

float AgeEstimator::EstimateAge(const RgbaImage& image, const FaceBox& face, std::string* error_out) {
    if (!impl_->loaded) {
        if (error_out) {
            *error_out = "age estimator not loaded";
        }
        return -1.0f;
    }
    const float bw = face.x1 - face.x0;
    const float bh = face.y1 - face.y0;
    const float side = std::max(bw, bh) * 1.3f;
    const float cx = (face.x0 + face.x1) / 2.0f;
    const float cy = (face.y0 + face.y1) / 2.0f;

    constexpr int kSize = 224;
    const std::vector<float> tensor = PrepareFaceTensor(image, cx, cy, side, kSize, true);
    std::vector<AI::Onnx::TensorView> outs;
    if (!RunSingleInput(impl_->session, tensor, 3, kSize, kSize, outs, error_out)) {
        return -1.0f;
    }
    if (outs.empty()) {
        return -1.0f;
    }
    // Prefer a dedicated "age" output when named; otherwise first tensor.
    const AI::Onnx::TensorView* chosen = &outs[0];
    for (const auto& o : outs) {
        if (o.name.find("age") != std::string::npos) {
            chosen = &o;
            break;
        }
    }
    int64_t total = 1;
    for (int64_t d : chosen->dims) {
        total *= d;
    }
    if (!chosen->data || total == 0) {
        if (error_out) *error_out = "empty age output";
        return -1.0f;
    }
    if (total == 1) {
        return chosen->data[0];  // scalar regression
    }
    if (total == 101) {
        // 101-bin distribution: expected value.
        float expected = 0.0f;
        float sum = 0.0f;
        for (int i = 0; i < 101; ++i) {
            const float p = chosen->data[i];
            expected += i * p;
            sum += p;
        }
        return sum > 1e-6f ? expected / sum : expected;
    }
    return chosen->data[0];
}

// ---- FaceTracker ------------------------------------------------------------

std::vector<TrackedFace>& FaceTracker::Update(const std::vector<FaceBox>& detections) {
    std::vector<bool> matched(detections.size(), false);
    for (TrackedFace& track : tracks_) {
        const float tcx = (track.box.x0 + track.box.x1) / 2.0f + track.velocity_x;
        const float tcy = (track.box.y0 + track.box.y1) / 2.0f + track.velocity_y;
        float best_dist = 1e30f;
        int best_idx = -1;
        for (size_t i = 0; i < detections.size(); ++i) {
            if (matched[i]) {
                continue;
            }
            const float dcx = (detections[i].x0 + detections[i].x1) / 2.0f;
            const float dcy = (detections[i].y0 + detections[i].y1) / 2.0f;
            const float dist = std::hypot(dcx - tcx, dcy - tcy);
            if (dist < best_dist) {
                best_dist = dist;
                best_idx = static_cast<int>(i);
            }
        }
        const float track_size = std::max(track.box.x1 - track.box.x0, track.box.y1 - track.box.y0);
        if (best_idx >= 0 && best_dist < track_size * 0.75f) {
            const FaceBox& d = detections[static_cast<size_t>(best_idx)];
            const float new_cx = (d.x0 + d.x1) / 2.0f;
            const float new_cy = (d.y0 + d.y1) / 2.0f;
            const float old_cx = (track.box.x0 + track.box.x1) / 2.0f;
            const float old_cy = (track.box.y0 + track.box.y1) / 2.0f;
            // Exponential velocity smoothing damps single-frame jitter.
            track.velocity_x = 0.6f * track.velocity_x + 0.4f * (new_cx - old_cx);
            track.velocity_y = 0.6f * track.velocity_y + 0.4f * (new_cy - old_cy);
            track.box = d;
            track.frames_since_seen = 0;
            matched[static_cast<size_t>(best_idx)] = true;
        } else {
            track.frames_since_seen++;
        }
    }
    // New detections become tracks.
    for (size_t i = 0; i < detections.size(); ++i) {
        if (!matched[i]) {
            TrackedFace t;
            t.id = next_id_++;
            t.box = detections[i];
            tracks_.push_back(t);
        }
    }
    // Retire tracks missing for more than 10 frames.
    tracks_.erase(std::remove_if(tracks_.begin(), tracks_.end(),
                                 [](const TrackedFace& t) { return t.frames_since_seen > 10; }),
                  tracks_.end());
    return tracks_;
}

}  // namespace XER::MVE
