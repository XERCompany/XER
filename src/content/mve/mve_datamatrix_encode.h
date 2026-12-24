#pragma once

// Data Matrix ECC200 encoding (ISO/IEC 16022) — ASCII encodation scheme:
// digit pairs compress to single codewords, ASCII chars map +1, padding
// follows the 253-state pseudo-random rule. Output mirrors the decoder
// geometry exactly so round-trip tests verify both directions.

#include <cstdint>
#include <string>
#include <vector>

namespace XER::MVE {

// Encode text into a square Data Matrix module grid (1 = dark). Returns
// false when the payload exceeds the largest supported symbol (144x144,
// ASCII scheme) or contains non-ASCII bytes.
bool EncodeDataMatrix(const std::string& text, std::vector<uint8_t>* modules,
                      int* dimension);

}  // namespace XER::MVE
