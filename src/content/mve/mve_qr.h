#pragma once

// QR Code detection and decoding (model 2, versions 1-40, all EC levels).
//
// Detection locates the three finder patterns by their characteristic
// 1:1:3:1:1 run-length signature, estimates the module grid from pattern
// spacing, samples it perspectively, then decodes: format info (BCH
// corrected), data unmasking, zigzag codeword walk, block deinterleaving,
// Reed-Solomon correction (mve_reed_solomon), and segment decoding
// (numeric/alphanumeric/byte/kanji-as-raw).

#include "mve_image.h"

#include <string>
#include <vector>

namespace XER::MVE {

struct QrResult {
    bool valid = false;
    std::string text;          // decoded payload (UTF-8 where determinable)
    std::string ec_level;      // "L" | "M" | "Q" | "H"
    int version = 0;           // 1..40
    // Corner positions of the symbol in image coordinates (tl, tr, br, bl of
    // the outer boundary) for overlay rendering.
    float corners[4][2]{};
    std::string error;         // populated when valid == false
    bool inverted = false;
    bool mirrored = false;
};

// Decode up to 16 separate QR symbols, including inverted and mirrored
// prints. Identical payloads in different locations are retained.
std::vector<QrResult> DecodeQrMulti(const GrayImage& src, size_t limit = 8);
QrResult DecodeQr(const GrayImage& src);

// Decode from an already-sampled square module grid (1 bit per module,
// row-major, dark = 1). Exposed for testing with synthetic grids.
QrResult DecodeQrGrid(const std::vector<uint8_t>& modules, int dimension);

}  // namespace XER::MVE
