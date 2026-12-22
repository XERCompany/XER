#include "mve_barcode.h"
#include <array>
#include <span>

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

std::string DecodeEan(std::span<const uint8_t> modules, int side) {
    const int middle = 3 + side * 7;
    const int size = middle + 5 + side * 7 + 3;
    if (modules.size() < static_cast<size_t>(size)) return {};
    for (int i = 0; i < 3; ++i) {
        if (modules[i] != (1 - i % 2) || modules[size - 3 + i] != (1 - i % 2)) return {};
    }
    for (int i = 0; i < 5; ++i) {
        if (modules[middle + i] != i % 2) return {};
    }
    int parity = 0;
    std::string digits;
    for (int i = 0; i < side * 2; ++i) {
        const bool right = i >= side;
        const int start = 3 + i * 7 + (right ? 5 : 0);
        int bits = 0;
        for (int j = 0; j < 7; ++j) bits = bits * 2 + modules[start + j];
        int digit = 0;
        for (; digit < 10; ++digit) {
            const int l = kL[digit], r = l ^ 0x7f;
            if (bits == (right ? r : l)) break;
            if (!right && side == 6 && bits == Reverse7(r)) {
                parity |= 1 << (5 - i);
                break;
            }
        }
        if (digit == 10) return {};
        digits += static_cast<char>('0' + digit);
    }
    if (side == 6) {
        const auto first = std::find(std::begin(kParity), std::end(kParity), parity);
        if (first == std::end(kParity)) return {};
        digits.insert(digits.begin(), static_cast<char>('0' + (first - kParity)));
    }
    int sum = 0, weight = 1;
    for (auto it = digits.rbegin(); it != digits.rend(); ++it) {
        sum += (*it - '0') * weight;
        weight = 4 - weight;
    }
    return sum % 10 == 0 ? digits : std::string{};
}

struct Run {
    int x;
    int length;
    bool dark;
};

std::vector<Run> Runs(const std::vector<uint8_t>& line) {
    std::vector<Run> runs;
    if (line.empty()) return runs;
    auto [lo, hi] = std::minmax_element(line.begin(), line.end());
    if (*hi - *lo < 16) return runs;
    const int threshold = (*lo + *hi) / 2;
    for (int x = 0; x < static_cast<int>(line.size()); ++x) {
        const bool dark = line[x] <= threshold;
        if (runs.empty() || runs.back().dark != dark) runs.push_back({x, 0, dark});
        ++runs.back().length;
    }
    return runs;
}

struct Hit {
    std::string text;
    const char* type = "";
    int begin = 0, end = 0;
};

Hit ReadEan(std::span<const Run> runs, int side) {
    // Each encoded digit contributes four runs. The guards contribute 3+5+3.
    const size_t count = 11 + side * 8;
    if (runs.size() < count) return {};
    const int start = runs.front().x;
    const int end = runs[count - 1].x + runs[count - 1].length;
    const int n = 11 + side * 14;
    const float pitch = static_cast<float>(end - start) / n;
    if (pitch < 1.0f) return {};
    for (int i = 0; i < 3; ++i) {
        if (std::abs(runs[i].length - pitch) > pitch * 0.65f) return {};
    }
    std::array<uint8_t, 95> bits{};
    size_t r = 0;
    for (int i = 0; i < n; ++i) {
        const float center = start + (i + 0.5f) * pitch;
        while (r + 1 < count && runs[r + 1].x <= center) ++r;
        bits[i] = (r % 2 == 0);
    }
    auto text = DecodeEan(bits, side);
    if (text.empty()) return {};
    const char* type = side == 4 ? "EAN-8" : (text.front() == '0' ? "UPC-A" : "EAN-13");
    return {std::move(text), type, start, end};
}

// Two-width symbols use a local estimate of the narrow element. A quiet
// zone at each end keeps ordinary high-contrast textures out of the decoder.
int WidthBit(const Run& run, float narrow) {
    const float ratio = run.length / narrow;
    if (ratio >= 0.55f && ratio <= 1.45f) return 0;
    if (ratio >= 1.65f && ratio <= 3.6f) return 1;
    return -1;
}

Hit ReadCode39(std::span<const Run> runs, int quiet) {
    // Each character occupies nine alternating elements with exactly three
    // wide elements. A narrow gap separates characters. '*' is the guard.
    constexpr char alphabet[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ-. $/+%*";
    constexpr int patterns[] = {
        0x034,0x121,0x061,0x160,0x031,0x130,0x070,0x025,0x124,0x064,
        0x109,0x049,0x148,0x019,0x118,0x058,0x00d,0x10c,0x04c,0x01c,
        0x103,0x043,0x142,0x013,0x112,0x052,0x007,0x106,0x046,0x016,
        0x181,0x0c1,0x1c0,0x091,0x190,0x0d0,0x085,0x184,0x0c4,0x0a8,
        0x0a2,0x08a,0x02a,0x094};
    if (runs.size() < 30) return {};
    const float narrow = (runs[0].length + runs[2].length + runs[3].length +
                          runs[5].length + runs[7].length + runs[8].length) / 6.0f;
    if (quiet < narrow * 4 || WidthBit(runs[1], narrow) != 1) return {};
    std::string text;
    for (size_t pos = 0; pos + 10 <= runs.size() && text.size() <= 128; pos += 10) {
        int bits = 0;
        for (size_t j = 0; j < 9; ++j) {
            const int bit = WidthBit(runs[pos + j], narrow);
            if (bit < 0) return {};
            bits = bits * 2 + bit;
        }
        const auto match = std::find(std::begin(patterns), std::end(patterns), bits);
        if (match == std::end(patterns)) return {};
        const char ch = alphabet[match - patterns];
        if (pos == 0) {
            if (ch != '*') return {};
        } else if (ch == '*') {
            if (text.empty() || runs[pos + 9].length < 4 * narrow) return {};
            return {std::move(text), "Code 39", runs[0].x, runs[pos + 9].x};
        } else {
            text += ch;
        }
        if (WidthBit(runs[pos + 9], narrow) != 0) return {};
    }
    return {};
}

Hit ReadItf14(std::span<const Run> runs, int quiet) {
    // GTIN-14, seven interleaved digit pairs between nnnn and wnn guards.
    if (runs.size() < 78) return {};
    const float narrow = (runs[4].x - runs[0].x) / 4.0f;
    if (quiet < 4 * narrow || runs[77].length < 4 * narrow) return {};
    for (int i = 0; i < 4; ++i) if (WidthBit(runs[i], narrow) != 0) return {};
    if (WidthBit(runs[74], narrow) != 1 || WidthBit(runs[75], narrow) != 0 ||
        WidthBit(runs[76], narrow) != 0) return {};
    constexpr int patterns[] = {6, 17, 9, 24, 5, 20, 12, 3, 18, 10};
    int sum = 0;
    std::string digits;
    for (int i = 0; i < 14; ++i) {
        int bits = 0;
        for (int j = 0; j < 5; ++j) {
            const int bit = WidthBit(runs[4 + 10 * (i / 2) + i % 2 + 2 * j], narrow);
            if (bit < 0) return {};
            bits = bits * 2 + bit;
        }
        const auto match = std::find(std::begin(patterns), std::end(patterns), bits);
        if (match == std::end(patterns)) return {};
        const int digit = static_cast<int>(match - patterns);
        digits += static_cast<char>('0' + digit);
        sum += (i % 2 ? 1 : 3) * digit;
    }
    if (sum % 10 != 0) return {};
    return {std::move(digits), "ITF-14", runs[0].x, runs[77].x};
}

int Code128Symbol(std::span<const Run> runs) {
    if (runs.size() < 6) return -1;
    const float pitch = (runs[5].x + runs[5].length - runs[0].x) / 11.0f;
    if (pitch < 1.0f) return -1;
    uint8_t widths[6];
    for (int k = 0; k < 6; ++k) {
        const long width = std::lround(runs[k].length / pitch);
        if (width < 1 || width > 4) return -1;
        widths[k] = static_cast<uint8_t>(width);
    }
    for (int i = 0; i <= 106; ++i) {
        if (std::equal(std::begin(widths), std::end(widths), kC128[i])) return i;
    }
    return -1;
}

Hit ReadCode128(std::span<const Run> runs) {
    if (runs.size() < 25) return {};
    const int start = Code128Symbol(runs);
    if (start < 103 || start > 105) return {};
    std::vector<int> values;
    size_t pos = 6;
    for (; pos + 7 <= runs.size() && values.size() <= 201; pos += 6) {
        const int v = Code128Symbol(runs.subspan(pos));
        if (v == 106) break;
        if (v < 0 || v >= 103) return {};
        values.push_back(v);
    }
    if (pos + 7 > runs.size() || values.size() < 2 || values.size() > 201) return {};
    // The stop symbol has a seventh run, a two-module termination bar.
    const float pitch = (runs[pos + 6].x - runs[pos].x) / 11.0f;
    if (std::abs(runs[pos + 6].length - 2 * pitch) > pitch * 0.65f) return {};
    const int checksum = values.back();
    values.pop_back();
    int sum = start;
    for (size_t i = 0; i < values.size(); ++i) sum += values[i] * static_cast<int>(i + 1);
    if (sum % 103 != checksum) return {};

    int set = start - 103;
    std::string text;
    for (size_t i = 0; i < values.size(); ++i) {
        int v = values[i];
        if (set == 2 && v < 100) {
            text += static_cast<char>('0' + v / 10);
            text += static_cast<char>('0' + v % 10);
        } else if (v == 102) {
            if (i != 0) text += '\x1d';  // GS1 FNC1 separator
        } else if (v >= 99) {
            if (101 - v == set) return {};  // unsupported FNC4
            set = 101 - v;
        } else {
            int alphabet = set;
            if (v == 98) {
                if (++i >= values.size()) return {};
                v = values[i];
                alphabet = 1 - set;
            }
            if (v >= 96) return {};
            text += static_cast<char>(alphabet == 0 && v >= 64 ? v - 64 : 32 + v);
        }
    }
    return {std::move(text), "Code 128", runs.front().x, runs[pos + 6].x + runs[pos + 6].length};
}

}  // namespace

std::string DecodeEan13Scanline(const std::vector<uint8_t>& line) {
    for (size_t i = 0; i + 95 <= line.size(); ++i) {
        auto text = DecodeEan(std::span(line).subspan(i), 6);
        if (!text.empty()) return text;
    }
    return {};
}

std::string DecodeCode128Scanline(const std::vector<uint8_t>& line) {
    const auto runs = Runs(line);
    for (size_t i = 0; i + 25 <= runs.size(); ++i) {
        if (!runs[i].dark) continue;
        auto hit = ReadCode128(std::span(runs).subspan(i));
        if (!hit.text.empty()) return hit.text;
    }
    return {};
}

BarcodeResult DecodeBarcode(const GrayImage& src) {
    BarcodeResult result;
    if (!src.Valid()) {
        result.error = "invalid image";
        return result;
    }
    struct Vote {
        BarcodeResult hit;
        int count = 0;
    };
    std::map<std::pair<std::string, std::string>, Vote> votes;
    for (bool vertical : {false, true}) {
        const int length = vertical ? src.height : src.width;
        const int rows = vertical ? src.width : src.height;
        if (length < 40) continue;
        std::vector<uint8_t> line(length);
        const int samples = std::min(rows, 31);
        for (int s = 0; s < samples; ++s) {
            const int row = static_cast<int>((2LL * s + 1) * rows / (2 * samples));
            for (int x = 0; x < length; ++x) line[x] = vertical ? src.At(row, x) : src.At(x, row);
            for (bool reverse : {false, true}) {
                if (reverse) std::reverse(line.begin(), line.end());
                const auto runs = Runs(line);
                for (size_t i = 0; i + 25 <= runs.size(); ++i) {
                    // Bar polarity is relative to the first run. Accept both
                    // light-on-dark and dark-on-light symbols.
                    const auto tail = std::span(runs).subspan(i);
                    Hit hit = ReadEan(tail, 6);
                    if (hit.text.empty()) hit = ReadEan(tail, 4);
                    if (hit.text.empty()) hit = ReadCode128(tail);
                    if (hit.text.empty() && i && runs[i - 1].length >= 4) {
                        hit = ReadItf14(tail, runs[i - 1].length);
                        if (hit.text.empty()) hit = ReadCode39(tail, runs[i - 1].length);
                    }
                    if (hit.text.empty()) continue;
                    auto& vote = votes[{hit.type, hit.text}];
                    const float center = (hit.begin + hit.end - 1) * 0.5f;
                    const float axis = reverse ? length - 1 - center : center;
                    auto& box = vote.hit;
                    box.valid = true;
                    box.text = std::move(hit.text);
                    box.symbology = hit.type;
                    box.vertical = vertical;
                    box.center_x += vertical ? row : axis;
                    box.center_y += vertical ? axis : row;
                    box.half_width += (hit.end - hit.begin) * 0.5f;
                    ++vote.count;
                    break;
                }
            }
        }
    }
    int best = 0;
    for (const auto& [key, vote] : votes) {
        if (vote.count <= best) continue;
        result = vote.hit;
        best = vote.count;
        result.center_x /= best;
        result.center_y /= best;
        result.half_width /= best;
    }
    if (!result.valid) result.error = "no barcode found";
    return result;
}

}  // namespace XER::MVE
