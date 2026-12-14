#include "mve_barcode.h"
#include <cstdio>

#include "mve_preprocess.h"

#include <algorithm>
#include <cmath>
#include <map>

// EAN encoding tables are facts of the GS1 specification.
// L (odd parity) and G (even parity) left digits, R right digits — expressed
// as bar/space run widths, 4 runs per digit, 7 modules total.

namespace XER::MVE {

namespace {

// Width patterns per digit for L-codes (starting with a space? conventions
// below treat patterns as module bit strings of length 7, 1 = bar).
// L-code bits (space-start): digit -> 7-bit pattern.
static const uint8_t kL[10] = {
    0b0001101, 0b0011001, 0b0010011, 0b0111101, 0b0100011,
    0b0110001, 0b0101111, 0b0111011, 0b0110111, 0b0001011};
// G-code is the bit-reverse of R; R is the complement of L.
// Precompute at runtime instead of tables where possible.

uint8_t Reverse7(uint8_t v) {
    uint8_t r = 0;
    for (int i = 0; i < 7; ++i) {
        if (v & (1 << i)) {
            r |= 1 << (6 - i);
        }
    }
    return r;
}

// First-digit parity patterns (positions of G digits among the 6 left
// digits; index = first digit).
static const uint8_t kParity[10] = {
    0b000000, 0b001011, 0b001101, 0b001110, 0b010011,
    0b011001, 0b011100, 0b010101, 0b010110, 0b011010};

struct ScanDecode {
    std::string digits;
    float start_x = 0.0f;
    float end_x = 0.0f;
    bool valid = false;
};

// Attempt EAN-13 decode on a binary run starting at some offset.
// scanline: 1 = bar (dark), 0 = space. We search for the quiet-zone +
// guard pattern 101 then read 6 left digits, center guard 01010, 6 right
// digits, end guard 101.
ScanDecode TryDecodeEan13At(const std::vector<uint8_t>& line, size_t start) {
    ScanDecode out;
    const size_t n = line.size();
    if (start + 95 > n) {
        return out;  // EAN-13 is exactly 95 modules
    }
    // Estimate module width from the guard pattern: the start guard is 3
    // modules (1-1-1) but single modules are unreliable in pixels; instead
    // assume `line` is already one bit per module (normalized upstream).
    auto bit = [&](size_t i) -> int { return line[start + i]; };
    // Guards.
    if (!(bit(0) == 1 && bit(1) == 0 && bit(2) == 1)) {
        return out;
    }
    if (!(bit(45) == 0 && bit(46) == 1 && bit(47) == 0 && bit(48) == 1 && bit(49) == 0)) {
        return out;
    }
    if (!(bit(92) == 1 && bit(93) == 0 && bit(94) == 1)) {
        return out;
    }
    auto read_digit = [&](size_t offset, bool right_side, int& digit, bool& odd_parity) -> bool {
        uint8_t pattern = 0;
        for (int i = 0; i < 7; ++i) {
            pattern |= static_cast<uint8_t>(bit(offset + i) << (6 - i));
        }
        for (int d = 0; d < 10; ++d) {
            const uint8_t l = kL[d];
            const uint8_t r = static_cast<uint8_t>(l ^ 0x7F);
            const uint8_t g = Reverse7(r);
            if (right_side) {
                if (pattern == r) {
                    digit = d;
                    odd_parity = true;
                    return true;
                }
            } else {
                if (pattern == l) {
                    digit = d;
                    odd_parity = true;
                    return true;
                }
                if (pattern == g) {
                    digit = d;
                    odd_parity = false;
                    return true;
                }
            }
        }
        return false;
    };

    std::string digits;
    uint8_t parity_mask = 0;
    for (int i = 0; i < 6; ++i) {
        int digit = -1;
        bool odd = true;
        if (!read_digit(3 + i * 7, false, digit, odd)) {
            return out;
        }
        digits += static_cast<char>('0' + digit);
        if (!odd) {
            parity_mask |= 1 << (5 - i);
        }
    }
    // First digit from parity pattern.
    int first = -1;
    for (int d = 0; d < 10; ++d) {
        if (kParity[d] == parity_mask) {
            first = d;
            break;
        }
    }
    if (first < 0) {
        return out;
    }
    digits = static_cast<char>('0' + first) + digits;
    for (int i = 0; i < 6; ++i) {
        int digit = -1;
        bool odd = true;
        if (!read_digit(50 + i * 7, true, digit, odd)) {
            return out;
        }
        digits += static_cast<char>('0' + digit);
    }
    // Checksum: sum odd positions (1-indexed from left) *1 + even *3.
    int sum = 0;
    for (int i = 0; i < 12; ++i) {
        const int d = digits[i] - '0';
        sum += (i % 2 == 0) ? d : 3 * d;
    }
    const int check = (10 - sum % 10) % 10;
    if (check != digits[12] - '0') {
        return out;
    }
    out.digits = digits;
    out.valid = true;
    return out;
}

}  // namespace

std::string DecodeEan13Scanline(const std::vector<uint8_t>& scanline) {
    // Scan for a quiet-zone-then-guard start anywhere along the line.
    for (size_t start = 0; start + 95 <= scanline.size(); ++start) {
        ScanDecode d = TryDecodeEan13At(scanline, start);
        if (d.valid) {
            return d.digits;
        }
    }
    return {};
}

BarcodeResult DecodeBarcode(const GrayImage& src) {
    BarcodeResult result;
    if (!src.Valid()) {
        result.error = "invalid image";
        return result;
    }
    const GrayImage binary = BinarizeOtsu(GaussianBlur(src, 1.0f));
    const int w = binary.width;
    const int h = binary.height;

    // Vote across multiple scanlines.
    std::map<std::string, int> votes;
    float best_center_y = 0.0f;
    const int rows[] = {h / 2, h / 3, 2 * h / 3, h / 4, 3 * h / 4, h / 2 - h / 8, h / 2 + h / 8};
    for (int y : rows) {
        if (y < 0 || y >= h) {
            continue;
        }
        // Run-length encode the row, then normalize to module bits: estimate
        // module width from the minimum run length near the guard patterns.
        std::vector<uint8_t> raw(static_cast<size_t>(w));
        for (int x = 0; x < w; ++x) {
            raw[static_cast<size_t>(x)] = binary.At(x, y) == 0 ? 1 : 0;
        }
        // Sub-sample normalization: scan pixel-level for guard start, then
        // resample 95 modules over the barcode pixel span.
        // Simple approach: try a range of module widths and offsets.
        for (float module = 1.0f; module <= 6.0f; module += 0.25f) {
            const int span = static_cast<int>(module * 95);
            if (span > w) {
                break;
            }
            for (int start = 0; start + span <= w; start += std::max(1, static_cast<int>(module))) {
                // Verify guard signatures before committing to a full decode.
                auto pix = [&](float mx) -> int {
                    const int x = start + static_cast<int>(mx * module + module * 0.5f);
                    return (x >= 0 && x < w) ? raw[static_cast<size_t>(x)] : 0;
                };
                if (!(pix(0) == 1 && pix(1) == 0 && pix(2) == 1)) {
                    continue;
                }
                std::vector<uint8_t> modules(95);
                for (int i = 0; i < 95; ++i) {
                    modules[static_cast<size_t>(i)] = static_cast<uint8_t>(pix(static_cast<float>(i)));
                }
                ScanDecode d = TryDecodeEan13At(modules, 0);
                if (d.valid) {
                    votes[d.digits] += 2;  // validated hit counts double
                    best_center_y = static_cast<float>(y);
                }
            }
        }
    }

    if (votes.empty()) {
        result.error = "no barcode found";
        return result;
    }
    const auto best = std::max_element(votes.begin(), votes.end(),
                                       [](const auto& a, const auto& b) { return a.second < b.second; });
    result.valid = true;
    result.text = best->first;
    result.center_y = best_center_y;
    result.center_x = src.width / 2.0f;
    result.symbology = (best->first[0] == '0') ? "UPC-A" : "EAN-13";
    return result;
}

// ---- Code 128 -------------------------------------------------------------

namespace {

// Code 128 symbol patterns: 106 symbols, each 11 modules wide encoded as
// 6 alternating bar/space widths (sum of bar widths even, spaces odd).
// Generated from the specification widths table.
const uint8_t kC128[107][6] = {
    {2,1,2,2,2,2},{2,2,2,1,2,2},{2,2,2,2,2,1},{1,2,1,2,2,3},{1,2,1,3,2,2},
    {1,3,1,2,2,2},{1,2,2,2,1,3},{1,2,2,3,1,2},{1,3,2,2,1,2},{2,2,1,2,1,3},
    {2,2,1,3,1,2},{2,3,1,2,1,2},{1,1,2,2,3,2},{1,2,2,1,3,2},{1,2,2,2,3,1},
    {1,1,3,2,2,2},{1,2,3,1,2,2},{1,2,3,2,2,1},{2,2,3,2,1,1},{2,2,1,1,3,2},
    {2,2,1,2,3,1},{2,1,3,2,1,2},{2,2,3,1,1,2},{3,1,2,1,3,1},{3,1,1,2,2,2},
    {3,2,1,1,2,2},{3,2,1,2,2,1},{3,1,2,2,1,2},{3,2,2,1,1,2},{3,2,2,2,1,1},
    {2,1,2,1,2,3},{2,1,2,3,2,1},{2,3,2,1,2,1},{1,1,1,3,2,3},{1,3,1,1,2,3},
    {1,3,1,3,2,1},{1,1,2,3,1,3},{1,3,2,1,1,3},{1,3,2,3,1,1},{2,1,1,3,1,3},
    {2,3,1,1,1,3},{2,3,1,3,1,1},{1,1,2,1,3,3},{1,1,2,3,3,1},{1,3,2,1,3,1},
    {1,1,3,1,2,3},{1,1,3,3,2,1},{1,3,3,1,2,1},{3,1,3,1,2,1},{2,1,1,3,3,1},
    {2,3,1,1,3,1},{2,1,3,1,1,3},{2,1,3,3,1,1},{2,1,3,1,3,1},{3,1,1,1,2,3},
    {3,1,1,3,2,1},{3,3,1,1,2,1},{3,1,2,1,1,3},{3,1,2,3,1,1},{3,3,2,1,1,1},
    {3,1,4,1,1,1},{2,2,1,4,1,1},{4,3,1,1,1,1},{1,1,1,2,2,4},{1,1,1,4,2,2},
    {1,2,1,1,2,4},{1,2,1,4,2,1},{1,4,1,1,2,2},{1,4,1,2,2,1},{1,1,2,2,1,4},
    {1,1,2,4,1,2},{1,2,2,1,1,4},{1,2,2,4,1,1},{1,4,2,1,1,2},{1,4,2,2,1,1},
    {2,4,1,2,1,1},{2,2,1,1,1,4},{4,1,3,1,1,1},{2,4,1,1,1,2},{1,3,4,1,1,1},
    {1,1,1,2,4,2},{1,2,1,1,4,2},{1,2,1,2,4,1},{1,1,4,2,1,2},{1,2,4,1,1,2},
    {1,2,4,2,1,1},{4,1,1,2,1,2},{4,2,1,1,1,2},{4,2,1,2,1,1},{2,1,2,1,4,1},
    {2,1,4,1,2,1},{4,1,2,1,2,1},{1,1,1,1,4,3},{1,1,1,3,4,1},{1,3,1,1,4,1},
    {1,1,4,1,1,3},{1,1,4,3,1,1},{4,1,1,1,1,3},{4,1,1,3,1,1},{1,1,3,1,4,1},
    {1,1,4,1,3,1},{3,1,1,1,4,1},{4,1,1,1,3,1},{2,1,1,4,1,2},{2,1,1,2,1,4},
    {2,1,1,2,3,2},{2,3,3,1,1,1}
};

}  // namespace

std::string DecodeCode128Scanline(const std::vector<uint8_t>& scanline) {
    const int n = static_cast<int>(scanline.size());
    uint8_t lo = 255, hi = 0;
    for (uint8_t v : scanline) {
        lo = std::min(lo, v);
        hi = std::max(hi, v);
    }
    if (hi - lo < 40) {
        return {};
    }
    const int thresh = (lo + hi) / 2;
    std::vector<int> runs;
    std::vector<bool> dark;
    int run = 1;
    for (int i = 1; i < n; ++i) {
        const bool b0 = scanline[i - 1] < thresh;
        const bool b1 = scanline[i] < thresh;
        if (b0 == b1) {
            ++run;
        } else {
            runs.push_back(run);
            dark.push_back(b0);
            run = 1;
        }
    }
    runs.push_back(run);
    dark.push_back(scanline[n - 1] < thresh);

    // Decode one symbol (6 runs) at run index ri. Returns symbol value or -1.
    auto decode_symbol = [&](size_t ri) -> int {
        if (ri + 6 > runs.size()) {
            return -1;
        }
        const float total = static_cast<float>(runs[ri] + runs[ri+1] + runs[ri+2] + runs[ri+3] + runs[ri+4] + runs[ri+5]);
        const float module = total / 11.0f;
        if (module < 0.5f) {
            return -1;
        }
        int widths[6];
        int wsum = 0;
        for (int k = 0; k < 6; ++k) {
            widths[k] = std::max(1, static_cast<int>(std::lround(runs[ri + k] / module)));
            wsum += widths[k];
        }
        if (wsum != 11) {
            return -1;  // width quantization must reproduce the 11-module grid
        }
        for (int sym = 0; sym < 107; ++sym) {
            if (sym == 106) {
                continue;  // stop is terminator structure, not data
            }
            bool eq = true;
            for (int k = 0; k < 6; ++k) {
                if (kC128[sym][k] != widths[k]) {
                    eq = false;
                    break;
                }
            }
            if (eq) {
                return sym;
            }
        }
        return -1;
    };

    for (size_t start = 0; start + 8 < runs.size() && start < 12; ++start) {
        if (!dark[start]) {
            continue;  // every symbol begins on a bar
        }
        std::vector<int> values;
        size_t ri = start;
        for (;;) {
            const int sym = decode_symbol(ri);
            if (sym < 0) {
                break;
            }
            values.push_back(sym);
            ri += 6;
            if (values.size() > 200) {
                break;
            }
        }
        // Layout: [start, data..., checksum] — anything trailing failed to
        // decode (typically the stop pattern, whose width signature differs).

        if (values.size() < 3) {
            continue;
        }
        const int start_val = values[0];
        if (start_val < 103 || start_val > 105) {
            continue;
        }
        const int check_pos = static_cast<int>(values.size()) - 1;
        int sum = start_val;
        for (int i = 1; i < check_pos; ++i) {
            sum += values[i] * i;
        }
        if (sum % 103 != values[check_pos]) {
            continue;
        }
        std::string out;
        int set = start_val == 103 ? 0 : start_val == 104 ? 1 : 2;
        bool good = true;
        for (int i = 1; i < check_pos && good; ++i) {
            const int v = values[i];
            if (v == 99) { set = 2; continue; }
            if (v == 100) { set = 1; continue; }
            if (v == 101) { set = 0; continue; }
            if (v >= 102) { good = false; break; }
            if (set == 2) {
                if (v <= 99) {
                    out += static_cast<char>('0' + v / 10);
                    out += static_cast<char>('0' + v % 10);
                } else {
                    good = false;
                }
            } else if (set == 1) {
                out += static_cast<char>(32 + v);
            } else {
                out += static_cast<char>(v < 64 ? 32 + v : v - 64);
            }
        }
        if (good && !out.empty()) {
            return out;
        }
    }
    return {};
}

}  // namespace XER::MVE

