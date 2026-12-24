#pragma once

// Data Matrix ECC200 decoding (ISO/IEC 16022).
//
// Detection locates the solid L-shaped finder border (two adjacent solid
// module edges) bounded by the dashed timing pattern on the opposite two
// edges, then samples square sizes 10x10..144x144. Codewords are extracted
// in the ECC200 utah-shaped placement order, Reed-Solomon corrected in
// GF(256)/0x11d (shared with QR — mve_reed_solomon), and decoded through
// the ASCII encodation scheme (digit pairs, upper-shifted ASCII, the C40/
// Text/X12/Base256 latches pass through as raw data in v1).
//
// Scope: square symbols, ASCII encodation complete; rectangular symbols
// and the full encodation zoo documented as follow-ups.

#include "mve_image.h"

#include <string>
#include <vector>

namespace XER::MVE {

struct DataMatrixResult {
    bool valid = false;
    std::string text;          // decoded payload
    int rows = 0;              // module dimensions (square: rows == cols)
    int cols = 0;
    float corners[4][2]{};     // image-space outline for overlays
    std::string error;
};

// Decode the strongest Data Matrix symbol in the image.
DataMatrixResult DecodeDataMatrix(const GrayImage& src);

// Decode an already-sampled module grid (1 = dark). Exposed for tests —
// covers codeword extraction, RS correction and encodation decoding.
DataMatrixResult DecodeDataMatrixGrid(const std::vector<uint8_t>& modules,
                                      int rows, int cols);

}  // namespace XER::MVE
