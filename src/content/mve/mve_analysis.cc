#include "mve_analysis.h"

#include <algorithm>
#include <cmath>

namespace XER::MVE {
namespace {

struct Moments {
    double sum = 0, squares = 0;
    size_t count = 0;
    void Add(double value) {
        sum += value;
        squares += value * value;
        ++count;
    }
    double Mean() const { return count ? sum / count : 0; }
    double Variance() const { return count ? std::max(0.0, squares / count - Mean() * Mean()) : 0; }
};

}  // namespace

FrameQuality AssessFrame(const GrayImage& image, const QualityThresholds& thresholds) {
    FrameQuality quality;
    if (!image.Valid()) return quality;
    Moments light, focus;
    for (int y = 0; y < image.height; ++y) {
        for (int x = 0; x < image.width; ++x) {
            const int center = image.At(x, y);
            light.Add(center);
            if (x > 0 && x + 1 < image.width && y > 0 && y + 1 < image.height) {
                focus.Add(image.At(x - 1, y) + image.At(x + 1, y) +
                          image.At(x, y - 1) + image.At(x, y + 1) - 4 * center);
            }
        }
    }
    quality.valid = true;
    quality.mean_luma = static_cast<float>(light.Mean());
    quality.contrast = static_cast<float>(std::sqrt(light.Variance()));
    quality.laplacian_variance = static_cast<float>(focus.Variance());
    quality.too_dark = quality.mean_luma < thresholds.min_luma;
    quality.too_bright = quality.mean_luma > thresholds.max_luma;
    quality.low_contrast = quality.contrast < thresholds.min_contrast;
    quality.blurry = quality.laplacian_variance < thresholds.min_laplacian_variance;
    return quality;
}

VisionAnalysis AnalyzeGray(const GrayImage& image, const AnalysisOptions& options) {
    VisionAnalysis result;
    result.quality = AssessFrame(image, options.quality);
    if (!result.quality.valid) {
        result.qr.error = result.barcode.error = "invalid image";
        return result;
    }
    if (options.qr_limit) {
        result.qr_codes = DecodeQrMulti(image, options.qr_limit);
        if (!result.qr_codes.empty()) result.qr = result.qr_codes.front();
        else result.qr.error = "no QR code found";
    }
    if (options.barcode) result.barcode = DecodeBarcode(image);
    if (options.document) result.document = DetectDocumentQuad(image, options.document_options);
    return result;
}

void DocumentCapture::Reset() {
    *this = {};
}

CaptureState DocumentCapture::Update(const VisionAnalysis& frame, int width, int height,
                                     const CaptureOptions& options) {
    if (width_ != width || height_ != height) Reset();
    if (width <= 0 || height <= 0 || !frame.document.valid) {
        Reset();
        return {};
    }
    width_ = width;
    height_ = height;
    if (!frame.quality.Usable() || !(frame.document.confidence >= options.min_confidence)) {
        stable_ = 0;
        return {};
    }
    const float tolerance = std::max(0.0f, options.max_corner_drift) *
                            std::hypot(static_cast<float>(width), static_cast<float>(height));
    for (int i = 0; i < 4; ++i) {
        const auto& p = frame.document.corners[i];
        const auto& a = anchor_.corners[i];
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || p.x < 0 || p.y < 0 ||
            p.x >= width || p.y >= height) {
            Reset();
            return {};
        }
        if (anchor_.valid && std::hypot(p.x - a.x, p.y - a.y) > tolerance) {
            stable_ = 0;
            captured_ = false;
        }
    }
    if (!stable_ && !captured_) anchor_ = frame.document;
    const int required = std::max(1, options.stable_frames);
    if (stable_ < required) ++stable_;
    const bool capture = !captured_ && stable_ >= required;
    captured_ |= capture;
    return {stable_, capture};
}

}  // namespace XER::MVE
