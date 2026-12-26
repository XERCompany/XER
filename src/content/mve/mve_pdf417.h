// PDF417 stacked barcode support: ECC-style encode/decode over GF(929).
// Scope: byte/text/numeric compaction decode (full), encode via byte or
// uppercase-text compaction (documented subset), image-space detection via
// start/stop pattern scan. Macro-PDF417 and ECI metadata beyond passthrough
// are documented follow-ups.
#pragma once

#include "mve_image.h"

#include <cstdint>
#include <string>
#include <vector>

namespace XER::MVE {

struct Pdf417Result {
    bool valid = false;
    std::string text;
    std::string error;
    int rows = 0;
    int cols = 0;
    int ec_level = 0;
    float corners[4][2] = {};
};

// Decode a module matrix (1 = bar/black). The matrix spans the full barcode
// including start/stop patterns: width must be (cols + 4) * 17 + 1 modules.
Pdf417Result DecodePdf417Grid(const std::vector<uint8_t>& modules,
                              int width, int height);

// Detect and decode PDF417 in a grayscale frame.
Pdf417Result DecodePdf417(const GrayImage& src);

}  // namespace XER::MVE
