#include "mve_ocr.h"

#include "../ai/onnx_session/onnx_session.h"
#include "mve_contour.h"
#include "mve_document.h"
#include "mve_homography.h"
#include "mve_preprocess.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

namespace XER::MVE {

std::string CtcGreedyDecode(const float* scores, int timesteps, int num_classes,
                            const std::vector<std::string>& dictionary, float* mean_confidence) {
    if (mean_confidence) *mean_confidence = 0;
    if (!scores || timesteps <= 0 || num_classes < 2) return {};
    std::string text;
    int prev_class = -1;
    float confidence_sum = 0.0f;
    int confidence_count = 0;
    for (int t = 0; t < timesteps; ++t) {
        const float* row = scores + static_cast<size_t>(t) * num_classes;
        int best = 0;
        float best_score = row[0];
        for (int c = 1; c < num_classes; ++c) {
            if (row[c] > best_score) {
                best_score = row[c];
                best = c;
            }
        }
        // Collapse repeats and drop blanks (class 0 is the CTC blank).
        if (best != 0 && best != prev_class) {
            const int dict_index = best - 1;  // blank occupies index 0
            if (dict_index >= 0 && dict_index < static_cast<int>(dictionary.size())) {
                text += dictionary[static_cast<size_t>(dict_index)];
                confidence_sum += best_score;
                ++confidence_count;
            }
        }
        prev_class = best;
    }
    if (mean_confidence) {
        *mean_confidence = confidence_count > 0 ? confidence_sum / confidence_count : 0.0f;
    }
    return text;
}

struct OcrEngine::Impl {
    AI::Onnx::Session det_session;
    AI::Onnx::Session rec_session;
    bool det_loaded = false;
    bool rec_loaded = false;
    std::vector<std::string> dictionary;
};

OcrEngine::OcrEngine() : impl_(std::make_unique<Impl>()) {}
OcrEngine::~OcrEngine() = default;

bool OcrEngine::LoadDetector(const std::string& onnx_path, std::string* error_out) {
    impl_->det_loaded = impl_->det_session.Load(onnx_path, "", error_out);
    return impl_->det_loaded;
}

bool OcrEngine::LoadRecognizer(const std::string& onnx_path, const std::string& dict_path,
                               std::string* error_out) {
    // Dictionary: one character per line (PP-OCR format). UTF-8 multi-byte
    // characters stay intact since each line is appended as a unit.
    std::ifstream file(dict_path);
    if (!file) {
        if (error_out) {
            *error_out = "dictionary not readable: " + dict_path;
        }
        return false;
    }
    std::vector<std::string> dictionary;
    std::string line;
    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (!line.empty()) {
            dictionary.push_back(line);
        }
    }
    if (dictionary.empty()) {
        if (error_out) {
            *error_out = "dictionary empty";
        }
        return false;
    }
    impl_->rec_loaded = impl_->rec_session.Load(onnx_path, "", error_out);
    if (impl_->rec_loaded) impl_->dictionary = std::move(dictionary);
    return impl_->rec_loaded;
}

bool OcrEngine::Ready() const {
    return impl_->det_loaded && impl_->rec_loaded;
}

std::string OcrEngine::RecognizeLine(const RgbaImage& line_image, float* confidence_out,
                                     std::string* error_out) {
    if (confidence_out) *confidence_out = 0;
    if (error_out) error_out->clear();
    if (!line_image.Valid()) {
        if (error_out) *error_out = "invalid OCR line image";
        return {};
    }
    if (!impl_->rec_loaded) {
        if (error_out) {
            *error_out = "recognizer not loaded";
        }
        return {};
    }
    // PP-OCR recognition geometry: height fixed at 48, width scaled by aspect
    // and clamped to [48, 320].
    constexpr int kHeight = 48;
    const float aspect = static_cast<float>(line_image.width) / std::max(1, line_image.height);
    const int width = std::clamp(static_cast<int>(std::lround(aspect * kHeight)), kHeight, 320);
    const RgbaImage resized = ResizeBilinear(line_image, width, kHeight);

    // Normalize to [-1, 1] (PP-OCR convention: (x/255 - 0.5) / 0.5).
    std::vector<float> tensor(static_cast<size_t>(3) * kHeight * width);
    const size_t plane = static_cast<size_t>(kHeight) * width;
    for (int y = 0; y < kHeight; ++y) {
        for (int x = 0; x < width; ++x) {
            const uint8_t* px = resized.Pixel(x, y);
            const size_t idx = static_cast<size_t>(y) * width + x;
            tensor[idx] = (px[0] / 255.0f - 0.5f) / 0.5f;
            tensor[plane + idx] = (px[1] / 255.0f - 0.5f) / 0.5f;
            tensor[2 * plane + idx] = (px[2] / 255.0f - 0.5f) / 0.5f;
        }
    }

    AI::Onnx::Input input;
    input.name = impl_->rec_session.InputNames().empty() ? std::string() : impl_->rec_session.InputNames()[0];
    input.dims = {1, 3, kHeight, width};
    input.data = tensor.data();
    std::vector<AI::Onnx::TensorView> outs;
    if (!impl_->rec_session.Run({input}, &outs, error_out) || outs.empty()) {
        return {};
    }
    const AI::Onnx::TensorView& out = outs[0];
    if (!out.data || !(out.dims.size() == 2 || (out.dims.size() == 3 && out.dims[0] == 1)) ||
        out.dims.back() < 2 || out.dims.back() > 100000 ||
        out.dims[out.dims.size() - 2] <= 0 || out.dims[out.dims.size() - 2] > 65536) {
        if (error_out) *error_out = "invalid OCR recognizer output";
        return {};
    }
    // Output [1, T, classes] (or [T, classes]).
    const int timesteps = static_cast<int>(out.dims[out.dims.size() - 2]);
    const int classes = static_cast<int>(out.dims[out.dims.size() - 1]);
    return CtcGreedyDecode(out.data, timesteps, classes, impl_->dictionary, confidence_out);
}

OcrResult OcrEngine::Recognize(const RgbaImage& image, std::string* error_out) {
    OcrResult result;
    if (error_out) error_out->clear();
    if (!image.Valid() || !Ready()) {
        result.error = image.Valid() ? "ocr models not loaded" : "invalid OCR image";
        if (error_out) {
            *error_out = result.error;
        }
        return result;
    }

    // Detection: resize so the long edge is 960 (PP-OCR default), normalize
    // with ImageNet stats.
    const int long_edge = std::max(image.width, image.height);
    float scale = 1.0f;
    if (long_edge > 960) {
        scale = 960.0f / long_edge;
    }
    // Dimensions must be multiples of 32 for the DB backbone.
    auto round32 = [](float v) { return std::max(32, static_cast<int>(v) / 32 * 32); };
    const int det_w = round32(image.width * scale);
    const int det_h = round32(image.height * scale);
    const RgbaImage resized = ResizeBilinear(image, det_w, det_h);
    std::vector<float> tensor(static_cast<size_t>(3) * det_h * det_w);
    const size_t plane = static_cast<size_t>(det_h) * det_w;
    static const float mean[3] = {0.485f, 0.456f, 0.406f};
    static const float stdv[3] = {0.229f, 0.224f, 0.225f};
    for (int y = 0; y < det_h; ++y) {
        for (int x = 0; x < det_w; ++x) {
            const uint8_t* px = resized.Pixel(x, y);
            const size_t idx = static_cast<size_t>(y) * det_w + x;
            tensor[idx] = (px[0] / 255.0f - mean[0]) / stdv[0];
            tensor[plane + idx] = (px[1] / 255.0f - mean[1]) / stdv[1];
            tensor[2 * plane + idx] = (px[2] / 255.0f - mean[2]) / stdv[2];
        }
    }

    AI::Onnx::Input input;
    input.name = impl_->det_session.InputNames().empty() ? std::string() : impl_->det_session.InputNames()[0];
    input.dims = {1, 3, det_h, det_w};
    input.data = tensor.data();
    std::vector<AI::Onnx::TensorView> outs;
    if (!impl_->det_session.Run({input}, &outs, &result.error) || outs.empty()) {
        if (result.error.empty()) result.error = "OCR detection failed";
        if (error_out) *error_out = result.error;
        return result;
    }
    // Probability map [1, 1, H, W] -> binary segmentation.
    const AI::Onnx::TensorView& prob = outs[0];
    if (!prob.data || prob.dims.size() < 2 || prob.dims.size() > 4 ||
        !std::all_of(prob.dims.begin(), prob.dims.end() - 2, [](int64_t d) { return d == 1; }) ||
        prob.dims.back() <= 0 || prob.dims.back() > 4096 ||
        prob.dims[prob.dims.size() - 2] <= 0 || prob.dims[prob.dims.size() - 2] > 4096) {
        result.error = "invalid OCR probability map";
        if (error_out) *error_out = result.error;
        return result;
    }
    const int map_h = static_cast<int>(prob.dims[prob.dims.size() - 2]);
    const int map_w = static_cast<int>(prob.dims[prob.dims.size() - 1]);
    GrayImage binary(map_w, map_h);
    for (int y = 0; y < map_h; ++y) {
        for (int x = 0; x < map_w; ++x) {
            const float p = prob.data[static_cast<size_t>(y) * map_w + x];
            binary.At(x, y) = p > 0.3f ? 255 : 0;
        }
    }
    binary = Dilate(binary, 1);

    // Extract boxes from contours, rectify each line, recognize.
    const float map_scale_x = static_cast<float>(image.width) / map_w;
    const float map_scale_y = static_cast<float>(image.height) / map_h;
    for (const Contour& contour : FindContours(binary)) {
        std::vector<Point2f> approx = ApproxPolygon(contour.points, contour.Perimeter() * 0.02f, true);
        if (approx.size() != 4) {
            // Fall back to the contour's min-area bounding quad via hull.
            approx = ConvexHull(contour.points);
            if (approx.size() != 4) {
                continue;
            }
        }
        Point2f corners[4] = {approx[0], approx[1], approx[2], approx[3]};
        // Scale back to image coordinates.
        for (auto& c : corners) {
            c.x *= map_scale_x;
            c.y *= map_scale_y;
        }
        OrderCornersTLTRBRBL(corners);
        const float line_w = std::max(std::hypot(corners[1].x - corners[0].x, corners[1].y - corners[0].y),
                                      std::hypot(corners[2].x - corners[3].x, corners[2].y - corners[3].y));
        const float line_h = std::max(std::hypot(corners[3].x - corners[0].x, corners[3].y - corners[0].y),
                                      std::hypot(corners[2].x - corners[1].x, corners[2].y - corners[1].y));
        if (line_w < 8.0f || line_h < 6.0f) {
            continue;
        }
        DocumentQuad quad;
        for (int i = 0; i < 4; ++i) {
            quad.corners[i] = corners[i];
        }
        quad.valid = true;
        RgbaImage line_img = ExtractDocument(image, quad, static_cast<int>(line_w), static_cast<int>(line_h));
        if (!line_img.Valid()) {
            continue;
        }
        OcrLine line;
        line.text = RecognizeLine(line_img, &line.confidence, &result.error);
        if (!result.error.empty()) {
            if (error_out) *error_out = result.error;
            break;
        }
        if (line.text.empty()) {
            continue;
        }
        for (int i = 0; i < 4; ++i) {
            line.corners[i][0] = corners[i].x;
            line.corners[i][1] = corners[i].y;
        }
        result.lines.push_back(line);
    }
    return result;
}

}  // namespace XER::MVE
