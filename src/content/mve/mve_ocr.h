#pragma once

// OCR for MVE: two-stage pipeline in the PP-OCR tradition.
//
//   detection model (DB-style segmentation -> boxes) ->
//   per-box crop -> recognition model (CRNN/SVTR feature sequence) ->
//   CTC greedy decode with the model's character dictionary.
//
// Neural inference uses the ONNX session abstraction; segmentation-to-boxes
// contour extraction, perspective-corrected line cropping, CTC decoding and
// dictionary handling are hand-written.

#include "mve_image.h"
#include "mve_inference.h"

#include <memory>
#include <string>
#include <vector>

namespace XER::MVE {

struct OcrLine {
    std::string text;
    float confidence = 0.0f;
    // Box corners in image coordinates (tl, tr, br, bl).
    float corners[4][2]{};
};

struct OcrRow {
    std::string text;
    std::vector<size_t> regions;  // indices into the original OcrResult::lines
    std::string key, value;       // optional single "label: value" or "label=value" pair
};

struct OcrLayout {
    std::vector<OcrRow> rows;
    std::string text;  // UTF-8, one newline between rows
};

struct OcrResult {
    std::vector<OcrLine> lines;
    std::string error;

    // For upright, left-to-right documents. Preserve the original boxes and
    // scores so the caller can review each region on the source image.
    OcrLayout Layout(float min_confidence = 0.0f) const;
};

class OcrEngine {
public:
    OcrEngine();
    ~OcrEngine();
    OcrEngine(const OcrEngine&) = delete;
    OcrEngine& operator=(const OcrEngine&) = delete;

    // Detection model: input [1,3,H,W] normalized, output probability map.
    bool LoadDetector(const std::string& onnx_path, std::string* error_out = nullptr,
                      const InferenceOptions& options = {});
    // Recognition model: input [1,3,48,W] normalized (W variable), output
    // [1, T, num_chars+1] per-timestep class scores.
    bool LoadRecognizer(const std::string& onnx_path, const std::string& dict_path,
                        std::string* error_out = nullptr, const InferenceOptions& options = {});
    const ProviderReport& DetectorProviders() const;
    const ProviderReport& RecognizerProviders() const;
    bool Ready() const;

    OcrResult Recognize(const RgbaImage& image, std::string* error_out = nullptr);
    // Recognize a single pre-cropped line image (skips detection).
    std::string RecognizeLine(const RgbaImage& line_image, float* confidence_out = nullptr,
                              std::string* error_out = nullptr);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// CTC greedy decode: argmax per timestep, collapse repeats, drop blanks
// (index 0). Exposed for testing.
std::string CtcGreedyDecode(const float* scores, int timesteps, int num_classes,
                            const std::vector<std::string>& dictionary, float* mean_confidence = nullptr);

}  // namespace XER::MVE
