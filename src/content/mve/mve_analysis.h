#pragma once

#include "mve_barcode.h"
#include "mve_detect.h"
#include "mve_document.h"
#include "mve_face.h"
#include "mve_ocr.h"
#include "mve_qr.h"

namespace XER::MVE {

// Values are measured on 8-bit luma. Thresholds are heuristics and should be
// calibrated for the resolution and content of the particular camera.
struct QualityThresholds {
    float min_luma = 35;
    float max_luma = 240;
    float min_contrast = 18;
    float min_laplacian_variance = 45;
};

struct FrameQuality {
    bool valid = false;
    float mean_luma = 0;
    float contrast = 0;  // standard deviation
    float laplacian_variance = 0;
    bool too_dark = false;
    bool too_bright = false;
    bool low_contrast = false;
    bool blurry = false;
    bool Usable() const { return valid && !too_dark && !too_bright && !low_contrast && !blurry; }
};

FrameQuality AssessFrame(const GrayImage& image, const QualityThresholds& thresholds = {});

struct AnalysisOptions {
    size_t qr_limit = 8;  // 0 skips QR detection
    bool barcode = true;
    bool document = true;
    DocumentDetectionOptions document_options;
    QualityThresholds quality;
    // Only VisionEngine runs the following passes, and only with loaded models.
    bool objects = true;
    bool faces = true;
    bool ocr = true;
    DetectorOptions detector;
};

struct VisionAnalysis {
    QrResult qr;  // first symbol, retained for existing clients
    BarcodeResult barcode;
    DocumentQuad document;
    std::vector<Detection> objects;
    std::vector<FaceBox> faces;
    bool objects_enabled = false;
    bool faces_enabled = false;
    std::vector<QrResult> qr_codes;
    FrameQuality quality;
    OcrResult ocr;
    bool ocr_enabled = false;
    std::string object_error;
    std::string face_error;
};

// Model-free path for packed luma frames from cameras and decoders.
VisionAnalysis AnalyzeGray(const GrayImage& image, const AnalysisOptions& options = {});

struct CaptureOptions {
    int stable_frames = 4;
    float max_corner_drift = 0.015f;  // fraction of the frame diagonal
    float min_confidence = 0.6f;
};

struct CaptureState {
    int stable_frames = 0;
    bool should_capture = false;  // true once per stable sheet
};

// One instance per video stream. Compare to the first quad in a run so
// cumulative slow drift also cancels capture. No image data is retained.
class DocumentCapture {
public:
    CaptureState Update(const VisionAnalysis& frame, int width, int height,
                        const CaptureOptions& options = {});
    void Reset();

private:
    DocumentQuad anchor_;
    int width_ = 0, height_ = 0;
    int stable_ = 0;
    bool captured_ = false;
};

}  // namespace XER::MVE
