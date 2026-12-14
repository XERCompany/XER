#pragma once

// Photo enhancement suite: automatic corrections that turn camera photos
// into clean, print-ready images. All operations work on ImageBuffer in
// 8-bit RGB/RGBA space (convert first when needed).
//
//   AutoLevels        — percentile histogram stretch per channel or unified
//   AutoWhiteBalance  — gray-world / shades-of-gray / white-patch
//   BilateralFilter   — edge-preserving noise reduction (CUDA-dispatchable)
//   Clahe             — contrast-limited adaptive histogram equalization
//   ResizeLanczos     — high-quality resampling (a=3 kernel)
//   ToneMapReinhard / ToneMapAces — HDR -> LDR for EXR-loaded images

#include <cstdint>
#include <vector>

namespace image::tools {

struct Rgb8Image {
    int width = 0;
    int height = 0;
    int channels = 3;  // 3 = RGB, 4 = RGBA (alpha passes through untouched)
    std::vector<uint8_t> pixels;

    bool Valid() const {
        return width > 0 && height > 0 && channels >= 3 &&
               pixels.size() >= static_cast<size_t>(width) * height * channels;
    }
};

// --- Automatic corrections ------------------------------------------------

// Percentile stretch: clips `clip` fraction of pixels at both tails of the
// luminance histogram (or per-channel when per_channel is set). Returns
// false when the histogram is already nearly flat (nothing to gain).
bool AutoLevels(Rgb8Image& img, float clip = 0.02f, bool per_channel = false);

enum class WbMode { kGrayWorld, kShadesOfGray, kWhitePatch };

// Illuminant estimation + von Kries diagonal correction in linear-light
// approximation. kWhitePatch maps the brightest percentile to neutral.
bool AutoWhiteBalance(Rgb8Image& img, WbMode mode = WbMode::kShadesOfGray);

// --- Noise reduction ------------------------------------------------------

struct BilateralOptions {
    float sigma_space = 3.0f;    // spatial Gaussian, pixels
    float sigma_color = 25.0f;   // range Gaussian, intensity units
    int radius = 0;              // 0 = auto (2*sigma_space)
};

// Edge-preserving smoothing: denoises flat areas without bleeding across
// edges. O(w*h*r^2) — heavy math, CUDA-dispatchable in the mve kernels.
bool BilateralFilter(Rgb8Image& img, const BilateralOptions& options = {});

// --- Contrast --------------------------------------------------------------

struct ClaheOptions {
    int tile = 8;            // tiles per axis (tile x tile grid)
    float clip_limit = 2.0f; // contrast amplification cap, multiples of mean
};

// Local contrast enhancement: per-tile histogram equalization with clip
// limiting and bilinear blending across tile boundaries. Operates on
// luminance; chroma follows the luminance ratio.
bool Clahe(Rgb8Image& img, const ClaheOptions& options = {});

// --- Resampling ------------------------------------------------------------

// Lanczos-3 resampling with kernel normalization per output sample.
// Correctly handles both up- and downscaling (kernel widened when minifying).
bool ResizeLanczos(const Rgb8Image& src, Rgb8Image& dst, int out_w, int out_h);

// --- HDR tone mapping -------------------------------------------------------

// Input: linear-light float RGB (e.g. from the EXR decoder).
// Output: gamma-encoded sRGB 8-bit.
bool ToneMapReinhard(const float* rgb_linear, int width, int height, Rgb8Image& out);
bool ToneMapAces(const float* rgb_linear, int width, int height, Rgb8Image& out);

}  // namespace image::tools
