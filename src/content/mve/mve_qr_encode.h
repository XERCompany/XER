#pragma once

// QR encoding for MVE — byte-mode symbols, the complement of the decoder.
// Matrix assembly mirrors the decode geometry exactly, so encoder output is
// round-trip verified against DecodeQrGrid/DecodeQr.

#include "mve_image.h"

#include <cstdint>
#include <string>
#include <vector>

namespace XER::MVE {

struct QrEncodeOptions {
    // Error correction: 0=L 1=M 2=Q 3=H (M default — balanced density).
    int ec_level = 1;
    // Force a version (1-40) or auto-fit smallest when 0.
    int version = 0;
};

// Encode text (UTF-8 bytes) into a module grid. Returns false with error
// when the payload exceeds capacity even at version 40 for the level.
bool EncodeQr(const std::string& text, const QrEncodeOptions& options,
              std::vector<uint8_t>* modules_out, int* dimension_out, std::string* error_out = nullptr);

// Render a module grid to an image with quiet zone, scale pixels per module.
GrayImage RenderQrImage(const std::vector<uint8_t>& modules, int dimension,
                        int scale = 8, int quiet_modules = 4);

}  // namespace XER::MVE
