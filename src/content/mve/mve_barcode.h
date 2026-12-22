#pragma once

// 1D barcode decoding: EAN-13, UPC-A, EAN-8, Code 128, Code 39, ITF-14.
//
// Scanline-based: the image is reduced to row and column profiles,
// run-length encoded, and the module-width pattern of bars/spaces is matched
// against the EAN encoding tables. Multiple scanlines are voted for
// robustness — a barcode needs only one clean horizontal slice.

#include "mve_image.h"

#include <string>
#include <vector>

namespace XER::MVE {

struct BarcodeResult {
    bool valid = false;
    std::string symbology;  // "EAN-13" | "UPC-A" | "EAN-8" | "Code 128" | "Code 39" | "ITF-14"
    std::string text;       // payload (UPC-A keeps its leading EAN zero)
    float center_x = 0.0f;  // image-space center for overlays
    float center_y = 0.0f;
    float half_width = 0.0f;
    std::string error;
    bool vertical = false;  // half_width follows the scan axis
};

// Decode the highest-voted barcode in either orientation and polarity.
BarcodeResult DecodeBarcode(const GrayImage& src);

// Decode from a single binary scanline (true = bar/dark). Exposed for tests.
// Returns empty string when no valid EAN-13 pattern is present.
std::string DecodeEan13Scanline(const std::vector<uint8_t>& scanline);

// Decode a single grayscale scanline as Code 128. Returns empty on failure.
std::string DecodeCode128Scanline(const std::vector<uint8_t>& scanline);

}  // namespace XER::MVE
