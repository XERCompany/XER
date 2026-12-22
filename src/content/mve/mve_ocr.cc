#include "mve_ocr.h"

#include "../ai/onnx_session/onnx_session.h"
#include "mve_contour.h"
#include "mve_document.h"
#include "mve_homography.h"
#include "mve_preprocess.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <filesystem>
#include <limits>
#include <utility>

namespace XER::MVE {

OcrLayout OcrResult::Layout(float min_confidence) const {
    struct Region {
        size_t index;
        float x, y, height;
    };
    std::vector<Region> regions;
    for (size_t i = 0; i < lines.size(); ++i) {
        const auto& line = lines[i];
        if (line.text.empty() || !std::isfinite(line.confidence) || line.confidence < min_confidence) continue;
        float x = 0, y = 0;
        for (const auto& corner : line.corners) {
            x += 0.25f * corner[0];
            y += 0.25f * corner[1];
        }
        const auto& c = line.corners;
        const float h = 0.5f * ((c[3][1] - c[0][1]) + (c[2][1] - c[1][1]));
        if (std::isfinite(x) && std::isfinite(y) && std::isfinite(h) && h > 0)
            regions.push_back({i, x, y, h});
    }
    std::stable_sort(regions.begin(), regions.end(), [](const Region& a, const Region& b) {
        return a.y < b.y;
    });
    auto trim = [](const std::string& text) -> std::string {
        const auto first = text.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) return {};
        return text.substr(first, text.find_last_not_of(" \t\r\n") + 1 - first);
    };

    OcrLayout layout;
    for (size_t first = 0; first < regions.size();) {
        // Compare with the first center to avoid drifting into the next row.
        // Sort horizontally only within the final, disjoint row ranges.
        const Region& anchor = regions[first];
        size_t last = first + 1;
        while (last < regions.size() &&
               regions[last].y - anchor.y <= 0.5f * std::min(anchor.height, regions[last].height)) ++last;
        std::stable_sort(regions.begin() + first, regions.begin() + last, [](const Region& a, const Region& b) {
            return a.x < b.x;
        });
        OcrRow row;
        for (size_t j = first; j < last; ++j) {
            const size_t index = regions[j].index;
            const auto text = trim(lines[index].text);
            if (text.empty()) continue;
            if (!row.text.empty()) row.text += ' ';
            row.text += text;
            row.regions.push_back(index);
        }
        first = last;
        if (row.text.empty()) continue;
        const auto split = row.text.find_first_of(":=");
        if (split != std::string::npos && row.text.substr(split, 3) != "://") {
            auto key = trim(row.text.substr(0, split));
            auto value = trim(row.text.substr(split + 1));
            if (!value.empty() && key.find_first_not_of("0123456789 ") != std::string::npos) {
                row.key = std::move(key);
                row.value = std::move(value);
            }
        }
        if (!layout.text.empty()) layout.text += '\n';
        layout.text += row.text;
        layout.rows.push_back(std::move(row));
    }
    return layout;
}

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

const ProviderReport& OcrEngine::DetectorProviders() const { return impl_->det_session.Providers(); }
const ProviderReport& OcrEngine::RecognizerProviders() const { return impl_->rec_session.Providers(); }

bool OcrEngine::LoadDetector(const std::string& onnx_path, std::string* error_out,
                             const InferenceOptions& options) {
    impl_->det_loaded = impl_->det_session.LoadWithOptions(onnx_path, options, error_out);
    return impl_->det_loaded;
}

bool OcrEngine::LoadRecognizer(const std::string& onnx_path, const std::string& dict_path,
                               std::string* error_out, const InferenceOptions& options) {
    // Dictionary: one character per line (PP-OCR format). UTF-8 multi-byte
    // characters stay intact since each line is appended as a unit.
    std::ifstream file{std::filesystem::path(std::u8string(dict_path.begin(), dict_path.end()))};
    if (!file) {
        if (error_out) {
            *error_out = "dictionary not readable: " + dict_path;
        }
        return false;
    }
    std::vector<std::string> dictionary;
    std::string line;
    while (std::getline(file, line)) {
        if (dictionary.empty() && line.starts_with("\xef\xbb\xbf")) line.erase(0, 3);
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
    impl_->rec_loaded = impl_->rec_session.LoadWithOptions(onnx_path, options, error_out);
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
    // Preserve the aspect ratio when a recognizer has a fixed input width.
    // Pad unused columns with zero in normalized space, as in PP-OCR.
    const auto shape = impl_->rec_session.InputDims(0);
    if (shape.size() != 4 || shape[0] > 1 || (shape[1] > 0 && shape[1] != 3) ||
        shape[2] > 256 || shape[3] > 4096) {
        if (error_out) *error_out = "expected OCR recognizer input [1,3,H,W] up to 256x4096";
        return {};
    }
    const int height = shape[2] > 0 ? static_cast<int>(shape[2]) : 48;
    const double aspect = static_cast<double>(line_image.width) / line_image.height;
    const int scaled = static_cast<int>(std::clamp(std::round(aspect * height), 1.0, 4096.0));
    const int width = shape[3] > 0 ? static_cast<int>(shape[3]) : std::clamp(scaled, height, 320);
    const int used = shape[3] > 0 ? std::min(scaled, width) : width;
    const RgbaImage resized = ResizeBilinear(line_image, used, height);

    // Normalize to [-1, 1] (PP-OCR convention: (x/255 - 0.5) / 0.5).
    std::vector<float> tensor(static_cast<size_t>(3) * height * width);
    const size_t plane = static_cast<size_t>(height) * width;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < used; ++x) {
            const uint8_t* px = resized.Pixel(x, y);
            const size_t idx = static_cast<size_t>(y) * width + x;
            tensor[idx] = (px[0] / 255.0f - 0.5f) / 0.5f;
            tensor[plane + idx] = (px[1] / 255.0f - 0.5f) / 0.5f;
            tensor[2 * plane + idx] = (px[2] / 255.0f - 0.5f) / 0.5f;
        }
    }

    AI::Onnx::Input input;
    input.name = impl_->rec_session.InputNames().empty() ? std::string() : impl_->rec_session.InputNames()[0];
    input.dims = {1, 3, height, width};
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
    // Some PP-OCR exports include a final space but omit it from the file.
    if (classes == static_cast<int>(impl_->dictionary.size()) + 2 &&
        impl_->dictionary.back() != " ") impl_->dictionary.emplace_back(" ");
    if (classes != static_cast<int>(impl_->dictionary.size()) + 1) {
        if (error_out) *error_out = "OCR class count does not match the dictionary";
        return {};
    }
    return CtcGreedyDecode(out.data, timesteps, classes, impl_->dictionary, confidence_out);
}

namespace {

// DB predicts a shrunken text kernel. The minimum-area enclosing rectangle
// has a side parallel to a convex hull edge. Fit it before expanding each
// side by 1.5 * area / perimeter, in probability-map coordinates.
bool FitTextBox(const Contour& contour, int width, int height, Point2f (&corners)[4]) {
    const auto hull = ConvexHull(contour.points);
    if (hull.size() < 3) return false;
    float best = std::numeric_limits<float>::infinity();
    for (size_t i = 0; i < hull.size(); ++i) {
        const auto& a = hull[i];
        const auto& b = hull[(i + 1) % hull.size()];
        const float length = std::hypot(b.x - a.x, b.y - a.y);
        if (length < 1e-5f) continue;
        const float dx = (b.x - a.x) / length;
        const float dy = (b.y - a.y) / length;
        float left = 0, right = 0, top = 0, bottom = 0;
        for (const auto& p : hull) {
            const float x = (p.x - a.x) * dx + (p.y - a.y) * dy;
            const float y = (p.y - a.y) * dx - (p.x - a.x) * dy;
            left = std::min(left, x);
            right = std::max(right, x);
            top = std::min(top, y);
            bottom = std::max(bottom, y);
        }
        const float w = right - left, h = bottom - top;
        if (w * h >= best) continue;
        if (std::min(w, h) < 2) return false;
        best = w * h;
        const float pad = 1.5f * best / (2 * (w + h));
        auto project = [&](float x, float y) -> Point2f {
            return {std::clamp(a.x + x * dx - y * dy, 0.0f, float(width - 1)),
                    std::clamp(a.y + x * dy + y * dx, 0.0f, float(height - 1))};
        };
        corners[0] = project(left - pad, top - pad);
        corners[1] = project(right + pad, top - pad);
        corners[2] = project(right + pad, bottom + pad);
        corners[3] = project(left - pad, bottom + pad);
    }
    return std::isfinite(best);
}

}  // namespace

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
    const auto shape = impl_->det_session.InputDims(0);
    if (shape.size() != 4 || shape[0] > 1 || (shape[1] > 0 && shape[1] != 3) ||
        shape[2] > 4096 || shape[3] > 4096) {
        result.error = "expected OCR detector input [1,3,H,W] up to 4096x4096";
        if (error_out) *error_out = result.error;
        return result;
    }
    const int det_w = shape[3] > 0 ? static_cast<int>(shape[3]) : round32(image.width * scale);
    const int det_h = shape[2] > 0 ? static_cast<int>(shape[2]) : round32(image.height * scale);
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
    size_t candidates = 0;
    for (const Contour& contour : FindContours(binary)) {
        Point2f corners[4];
        if (!FitTextBox(contour, map_w, map_h, corners)) continue;
        if (++candidates > 1000) {
            result.error = "OCR candidate limit exceeded";
            if (error_out) *error_out = result.error;
            break;
        }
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
