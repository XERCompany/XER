#include "mve_qr.h"

#include <bit>

#include "mve_homography.h"
#include "mve_preprocess.h"
#include "mve_reed_solomon.h"

#include <algorithm>
#include <cmath>
#include <cstring>

// QR decoding pipeline following ISO 18004 and the algorithm structure of
// the Apache-2.0 zxing project, re-implemented in C++ for MVE. EC block
// table values are facts from the ISO 18004 specification (Table 9).

namespace XER::MVE {

namespace {

struct EcRow {
    int ecc_per_block;
    int count1;
    int data1;
    int count2;
    int data2;
};

// Rows are ordered L, M, Q, H per version. Alignment pattern centers are the
// ISO Table E.1 values embedded in the initializer comments.
struct VersionInfo {
    int alignment[7];
    int alignment_count;
    EcRow ec[4];  // L, M, Q, H
};

// Alignment centers per version (index 0 unused for v1).
struct VersionEntry {
    int align[7];
    EcRow ec[4];
};

// Generated from ISO 18004 Table 9 / Table E.1.
static const VersionEntry kVersions[41] = {
    {},
#include "qr_versions.inc"
};

int DimensionForVersion(int version) {
    return 17 + 4 * version;
}

// ---- Bit matrix helpers ---------------------------------------------------

struct BitMatrix {
    int size = 0;
    std::vector<uint8_t> bits;  // 1 = dark

    bool At(int x, int y) const { return bits[static_cast<size_t>(y) * size + x] != 0; }
    void Set(int x, int y, bool v) { bits[static_cast<size_t>(y) * size + x] = v ? 1 : 0; }
};

// ---- Format information ----------------------------------------------------
// BCH(15,5) with generator 0x537, masked with 0x5412 at encode time.
// Format bits layout: [ec1 ec0 m2 m1 m0] then 10 BCH parity bits.
// EC level indicator bits: L=01 M=00 Q=11 H=10.

int BchFormatEncode(int data5) {
    int v = data5 << 10;
    const int gen = 0x537;
    for (int bit = 14; bit >= 10; --bit) {
        if ((v >> bit) & 1) {
            v ^= gen << (bit - 10);
        }
    }
    return ((data5 << 10) | (v & 0x3FF)) ^ 0x5412;
}

int Hamming15(uint32_t a, uint32_t b) {
    return std::popcount(a ^ b);
}

// Returns format data5 (ec bits + mask) or -1.
int DecodeFormatBits(uint32_t bits15) {
    int best_dist = 16;
    int best_data = -1;
    for (int data = 0; data < 32; ++data) {
        const int encoded = BchFormatEncode(data);
        const int dist = Hamming15(bits15, static_cast<uint32_t>(encoded));
        if (dist < best_dist) {
            best_dist = dist;
            best_data = data;
        }
    }
    return best_dist <= 3 ? best_data : -1;
}

// ---- Version information (v7+) ----------------------------------------------
// BCH(18,6) generator 0x1F25, no mask.
int BchVersionEncode(int data6) {
    int v = data6 << 12;
    const int gen = 0x1F25;
    for (int bit = 17; bit >= 12; --bit) {
        if ((v >> bit) & 1) {
            v ^= gen << (bit - 12);
        }
    }
    return (data6 << 12) | (v & 0xFFF);
}

int DecodeVersionBits(uint32_t bits18) {
    int best_dist = 19;
    int best_version = -1;
    for (int v = 7; v <= 40; ++v) {
        const int dist = std::popcount(bits18 ^ static_cast<uint32_t>(BchVersionEncode(v)));
        if (dist < best_dist) {
            best_dist = dist;
            best_version = v;
        }
    }
    return best_dist <= 3 ? best_version : -1;
}

// ---- Data mask patterns ------------------------------------------------------

bool MaskBit(int pattern, int x, int y) {
    switch (pattern) {
        case 0: return ((y + x) % 2) == 0;
        case 1: return (y % 2) == 0;
        case 2: return (x % 3) == 0;
        case 3: return ((y + x) % 3) == 0;
        case 4: return ((y / 2 + x / 3) % 2) == 0;
        case 5: return ((x * y) % 2 + (x * y) % 3) == 0;
        case 6: return (((x * y) % 2 + (x * y) % 3) % 2) == 0;
        case 7: return (((x + y) % 2 + (x * y) % 3) % 2) == 0;
    }
    return false;
}

// ---- Function pattern ---------------------------------------------------------

// Mark modules belonging to function patterns (not data).
void BuildFunctionPattern(BitMatrix& fp, int version, const VersionEntry& entry) {
    const int dim = DimensionForVersion(version);
    fp.size = dim;
    fp.bits.assign(static_cast<size_t>(dim) * dim, 0);

    auto fill = [&](int x, int y, int w, int h) {
        for (int dy = 0; dy < h; ++dy) {
            for (int dx = 0; dx < w; ++dx) {
                fp.Set(x + dx, y + dy, true);
            }
        }
    };
    // Finder patterns + separators: 9x9 areas at three corners (clipped).
    fill(0, 0, 9, 9);
    fill(dim - 8, 0, 8, 9);
    fill(0, dim - 8, 9, 8);
    // Timing patterns.
    fill(8, 6, dim - 16, 1);
    fill(6, 8, 1, dim - 16);
    // Alignment patterns (5x5), skipping those overlapping finders.
    int acount = 0;
    while (acount < 7 && entry.align[acount] != 0) {
        ++acount;
    }
    for (int i = 0; i < acount; ++i) {
        for (int j = 0; j < acount; ++j) {
            const int cx = entry.align[i];
            const int cy = entry.align[j];
            const bool overlap = (cx == 6 && cy == 6) || (cx == 6 && cy == dim - 7) || (cx == dim - 7 && cy == 6);
            if (overlap) {
                continue;
            }
            fill(cx - 2, cy - 2, 5, 5);
        }
    }
    // Format info areas: row/col 8 near finders + the dark module.
    fill(8, 0, 1, 9);
    fill(0, 8, 9, 1);
    fill(8, dim - 8, 1, 8);   // bottom-left vertical copy (rows dim-8..dim-1 at col 8)? see below
    fill(dim - 8, 8, 8, 1);   // top-right horizontal copy
    fp.Set(8, dim - 8, true);  // dark module at (8, 4*version+9) = (8, dim-8)
    // Version info areas for v7+.
    if (version >= 7) {
        fill(0, dim - 11, 6, 3);
        fill(dim - 11, 0, 3, 6);
    }
}

// ---- Format info reading ------------------------------------------------------

uint32_t ReadFormatBits(const BitMatrix& m) {
    const int dim = m.size;
    // Copy 1: around top-left finder. Bit order per spec: bit 14..0 read as
    // (8,0..5),(8,7),(8,8),(7,8),(5..0,8) — use zxing order: bits are read
    // MSB first starting at (8,0) down the column then across row 8.
    uint32_t bits = 0;
    auto shift = [&](bool v) { bits = (bits << 1) | (v ? 1u : 0u); };
    for (int x = 0; x <= 5; ++x) shift(m.At(x, 8));
    shift(m.At(7, 8));
    shift(m.At(8, 8));
    shift(m.At(8, 7));
    for (int y = 5; y >= 0; --y) shift(m.At(8, y));
    const int format = DecodeFormatBits(bits);
    if (format >= 0) {
        return static_cast<uint32_t>(format);
    }
    // Copy 2: split between top-right and bottom-left.
    bits = 0;
    for (int y = dim - 1; y >= dim - 7; --y) shift(m.At(8, y));
    for (int x = dim - 8; x < dim; ++x) shift(m.At(x, 8));
    return static_cast<uint32_t>(DecodeFormatBits(bits));
}

// ---- Decoder entry on a sampled grid -----------------------------------------

}  // namespace

static QrResult DecodeQrGridNormal(const std::vector<uint8_t>& modules, int dimension) {
    QrResult result;
    BitMatrix m;
    m.size = dimension;
    m.bits = modules;

    const int format = static_cast<int>(ReadFormatBits(m));
    if (format < 0) {
        result.error = "format info unreadable";
        return result;
    }
    const int ec_indicator = (format >> 3) & 3;
    const int mask_pattern = format & 7;
    // Indicator bits: 01=L 00=M 11=Q 10=H mapped to row index L,M,Q,H = 0,1,2,3.
    int ec_row = -1;
    const char* ec_name = "?";
    switch (ec_indicator) {
        case 1: ec_row = 0; ec_name = "L"; break;
        case 0: ec_row = 1; ec_name = "M"; break;
        case 3: ec_row = 2; ec_name = "Q"; break;
        case 2: ec_row = 3; ec_name = "H"; break;
    }
    if (ec_row < 0) {
        result.error = "bad ec indicator";
        return result;
    }

    int version = (dimension - 17) / 4;
    if (version >= 7) {
        // Bottom-left copy, most significant bit first (ISO 18004).
        uint32_t vbits = 0;
        for (int i = 17; i >= 0; --i) {
            vbits = (vbits << 1) | m.At(i / 3, dimension - 11 + i % 3);
        }
        const int decoded = DecodeVersionBits(vbits);
        if (decoded > 0) {
            version = decoded;
        }
    }
    if (version < 1 || version > 40 || DimensionForVersion(version) != dimension) {
        result.error = "version/dimension mismatch";
        return result;
    }

    const VersionEntry& entry = kVersions[version];

    // Unmask data modules.
    BitMatrix unmasked = m;
    BitMatrix fp;
    BuildFunctionPattern(fp, version, entry);
    for (int y = 0; y < dimension; ++y) {
        for (int x = 0; x < dimension; ++x) {
            if (!fp.At(x, y) && MaskBit(mask_pattern, x, y)) {
                unmasked.Set(x, y, !m.At(x, y));
            }
        }
    }

    // Zigzag read codewords: column pairs right-to-left, alternating
    // direction, skipping the vertical timing column 6 entirely.
    std::vector<uint8_t> codewords;
    int bit_count = 0;
    uint8_t current = 0;
    auto push_bit = [&](bool v) {
        current = static_cast<uint8_t>((current << 1) | (v ? 1 : 0));
        if (++bit_count == 8) {
            codewords.push_back(current);
            current = 0;
            bit_count = 0;
        }
    };
    bool upward = true;
    for (int col = dimension - 1; col > 0; col -= 2) {
        if (col == 6) {
            col = 5;  // skip the timing column pair-wise
        }
        const int row_start = upward ? dimension - 1 : 0;
        const int row_end = upward ? -1 : dimension;
        const int row_step = upward ? -1 : 1;
        for (int row = row_start; row != row_end; row += row_step) {
            for (int c = 0; c < 2; ++c) {
                const int x = col - c;
                if (!fp.At(x, row)) {
                    push_bit(unmasked.At(x, row));
                }
            }
        }
        upward = !upward;
    }

    // Deinterleave into blocks and RS-correct each.
    const EcRow& ec = entry.ec[ec_row];
    const int total_blocks = ec.count1 + ec.count2;
    const int block_data_max = std::max(ec.data1, ec.data2);
    std::vector<std::vector<uint8_t>> blocks(static_cast<size_t>(total_blocks));
    std::vector<int> block_data_lens(static_cast<size_t>(total_blocks));
    for (int b = 0; b < ec.count1; ++b) {
        block_data_lens[static_cast<size_t>(b)] = ec.data1;
    }
    for (int b = ec.count1; b < total_blocks; ++b) {
        block_data_lens[static_cast<size_t>(b)] = ec.data2;
    }
    // Data bytes interleave: byte i of block b at position b + i*total_blocks
    // for i < min(len), then long blocks' extra bytes follow.
    size_t cursor = 0;
    std::vector<std::vector<uint8_t>> data_parts(static_cast<size_t>(total_blocks));
    for (int b = 0; b < total_blocks; ++b) {
        data_parts[static_cast<size_t>(b)].reserve(static_cast<size_t>(block_data_max));
    }
    for (int i = 0; i < block_data_max; ++i) {
        for (int b = 0; b < total_blocks; ++b) {
            if (i < block_data_lens[static_cast<size_t>(b)]) {
                if (cursor >= codewords.size()) {
                    result.error = "codeword underrun (data)";
                    return result;
                }
                data_parts[static_cast<size_t>(b)].push_back(codewords[cursor++]);
            }
        }
    }
    // ECC bytes interleave similarly with uniform length ecc_per_block.
    std::vector<std::vector<uint8_t>> ecc_parts(static_cast<size_t>(total_blocks));
    for (int i = 0; i < ec.ecc_per_block; ++i) {
        for (int b = 0; b < total_blocks; ++b) {
            if (cursor >= codewords.size()) {
                result.error = "codeword underrun (ecc)";
                return result;
            }
            ecc_parts[static_cast<size_t>(b)].push_back(codewords[cursor++]);
        }
    }

    GaloisField256 gf;
    std::vector<uint8_t> data_stream;
    int corrected_any = 0;
    for (int b = 0; b < total_blocks; ++b) {
        std::vector<uint8_t> block = data_parts[static_cast<size_t>(b)];
        block.insert(block.end(), ecc_parts[static_cast<size_t>(b)].begin(), ecc_parts[static_cast<size_t>(b)].end());
        if (!ReedSolomonCorrect(gf, block.data(), static_cast<int>(block.size()), ec.ecc_per_block)) {
            result.error = "reed-solomon correction failed";
            return result;
        }
        corrected_any++;
        data_stream.insert(data_stream.end(), block.begin(), block.begin() + block_data_lens[static_cast<size_t>(b)]);
    }
    (void)corrected_any;

    // Segment decode.
    struct BitReader {
        const std::vector<uint8_t>& bytes;
        size_t bit_pos = 0;
        bool truncated = false;
        int Read(int n) {
            if (static_cast<size_t>(n) > Remaining()) {
                truncated = true;
                bit_pos = bytes.size() * 8;
                return 0;
            }
            int v = 0;
            for (int i = 0; i < n; ++i) {
                const size_t byte_idx = bit_pos / 8;
                const int bit_idx = 7 - (bit_pos % 8);
                v = (v << 1) | ((bytes[byte_idx] >> bit_idx) & 1);
                ++bit_pos;
            }
            return v;
        }
        size_t Remaining() const { return bytes.size() * 8 - bit_pos; }
    } reader{data_stream, 0};

    std::string text;
    static const char* kAlnum = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ $%*+-./:";
    const int version_group = version <= 9 ? 0 : (version <= 26 ? 1 : 2);
    auto count_bits = [&](int mode) -> int {
        static const int numeric[3] = {10, 12, 14};
        static const int alnum[3] = {9, 11, 13};
        static const int byte[3] = {8, 16, 16};
        static const int kanji[3] = {8, 10, 12};
        switch (mode) {
            case 1: return numeric[version_group];
            case 2: return alnum[version_group];
            case 4: return byte[version_group];
            case 8: return kanji[version_group];
        }
        return 0;
    };

    while (reader.Remaining() >= 4) {
        const int mode = reader.Read(4);
        if (mode == 0) {
            break;  // terminator
        }
        if (mode == 7) {
            // ECI assignment: variable length; read and discard value.
            const int first = reader.Read(8);
            if ((first & 0x80) == 0) {
                // single byte value already read; nothing more
            } else if ((first & 0xC0) == 0x80) {
                reader.Read(8);
            } else {
                reader.Read(16);
            }
            continue;
        }
        const int bits = count_bits(mode);
        if (bits == 0) {
            result.error = "unsupported mode";
            return result;
        }
        const int count = reader.Read(bits);
        if (mode == 1) {
            int remaining = count;
            while (remaining >= 3) {
                const int v = reader.Read(10);
                if (v >= 1000) { result.error = "numeric overflow"; return result; }
                text += static_cast<char>('0' + v / 100);
                text += static_cast<char>('0' + (v / 10) % 10);
                text += static_cast<char>('0' + v % 10);
                remaining -= 3;
            }
            if (remaining == 2) {
                const int v = reader.Read(7);
                if (v >= 100) { result.error = "numeric overflow"; return result; }
                text += static_cast<char>('0' + v / 10);
                text += static_cast<char>('0' + v % 10);
            } else if (remaining == 1) {
                const int v = reader.Read(4);
                if (v >= 10) { result.error = "numeric overflow"; return result; }
                text += static_cast<char>('0' + v);
            }
        } else if (mode == 2) {
            int remaining = count;
            while (remaining >= 2) {
                const int v = reader.Read(11);
                if (v >= 45 * 45) { result.error = "alnum overflow"; return result; }
                text += kAlnum[v / 45];
                text += kAlnum[v % 45];
                remaining -= 2;
            }
            if (remaining == 1) {
                const int v = reader.Read(6);
                if (v >= 45) { result.error = "alnum overflow"; return result; }
                text += kAlnum[v];
            }
        } else if (mode == 4) {
            for (int i = 0; i < count; ++i) {
                text += static_cast<char>(reader.Read(8));
            }
        } else if (mode == 8) {
            // Kanji: decode Shift-JIS pairs; output raw bytes as-is.
            for (int i = 0; i < count; ++i) {
                const int v = reader.Read(13);
                const int assembled = ((v / 0xC0) << 8) | (v % 0xC0);
                const int sjis = assembled + (assembled < 0x1F00 ? 0x8140 : 0xC140);
                text += static_cast<char>((sjis >> 8) & 0xFF);
                text += static_cast<char>(sjis & 0xFF);
            }
        }
    }

    if (reader.truncated) {
        result.error = "truncated QR segment";
        return result;
    }
    result.valid = true;
    result.text = std::move(text);
    result.ec_level = ec_name;
    result.version = version;
    return result;
}

namespace {

// ---- Image-space detection ------------------------------------------------------

struct FinderCandidate {
    float x = 0.0f;
    float y = 0.0f;
    float module_size = 0.0f;
    int count = 1;
    bool inverted = false;
};

// Check run lengths [b,w,b,w,b] for the 1:1:3:1:1 finder ratio.
bool MatchFinderRatio(const int runs[5], int& module_out) {
    const int total = runs[0] + runs[1] + runs[2] + runs[3] + runs[4];
    if (total < 7) {
        return false;
    }
    const float module = total / 7.0f;
    const float max_var = module / 2.5f;
    if (std::abs(module - runs[0]) < max_var && std::abs(module - runs[1]) < max_var &&
        std::abs(3.0f * module - runs[2]) < max_var * 1.5f && std::abs(module - runs[3]) < max_var &&
        std::abs(module - runs[4]) < max_var) {
        module_out = static_cast<int>(total);
        return true;
    }
    return false;
}

// Refine the vertical center and reject horizontal coincidences in text.
bool CrossCheck(const GrayImage& image, int x, int y, int span, float& center_y) {
    const uint8_t core = image.At(x, y);
    int runs[5]{};
    for (int step : {-1, 1}) {
        int pos = step < 0 ? y : y + 1;
        for (int i = 0; i < 3; ++i) {
            int& count = runs[2 + i * step];
            while (pos >= 0 && pos < image.height && (image.At(x, pos) == core) == (i != 1)) {
                if (++count > span) return false;
                pos += step;
            }
        }
        if (step < 0) center_y = static_cast<float>(y - runs[2] + 1);
    }
    center_y += (runs[2] - 1) * 0.5f;
    int height = 0;
    return MatchFinderRatio(runs, height) && std::abs(height - span) <= span * 0.45f;
}

std::vector<FinderCandidate> FindPatterns(const GrayImage& binary) {
    std::vector<FinderCandidate> candidates;
    const int step = std::max(1, binary.height / 480);
    for (int y = 0; y < binary.height; y += step) {
        int runs[5]{};
        int start = 0;
        for (int x = 1; x <= binary.width; ++x) {
            if (x < binary.width && binary.At(x, y) == binary.At(start, y)) continue;
            std::shift_left(std::begin(runs), std::end(runs), 1);
            runs[4] = x - start;
            start = x;
            int span = 0;
            if (!MatchFinderRatio(runs, span)) continue;
            const float cx = x - runs[4] - runs[3] - (runs[2] + 1) * 0.5f;
            const int mid = static_cast<int>(cx);
            float cy = 0;
            if (!CrossCheck(binary, mid, y, span, cy)) continue;
            const bool inverted = binary.At(mid, y) != 0;
            const float module = span / 7.0f;
            auto it = std::find_if(candidates.begin(), candidates.end(), [&](const FinderCandidate& c) {
                return inverted == c.inverted && std::abs(c.x - cx) < module * 2 &&
                       std::abs(c.y - cy) < module * 2;
            });
            if (it != candidates.end()) {
                ++it->count;
                it->x += (cx - it->x) / it->count;
                it->y += (cy - it->y) / it->count;
                it->module_size += (module - it->module_size) / it->count;
            } else if (candidates.size() < 512) {
                candidates.push_back({cx, cy, module, 1, inverted});
            }
        }
    }
    std::stable_sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) {
        return a.count > b.count;
    });
    if (candidates.size() > 64) candidates.resize(64);
    return candidates;
}

struct Triplet {
    size_t tl, tr, bl;
    int dimension;
    float error;
};

std::vector<Triplet> FindTriplets(const std::vector<FinderCandidate>& patterns) {
    std::vector<Triplet> out;
    for (size_t i = 0; i < patterns.size(); ++i) {
        const auto& a = patterns[i];
        for (size_t j = 0; j < patterns.size(); ++j) {
            const auto& b = patterns[j];
            if (i == j || a.inverted != b.inverted) continue;
            const float bx = b.x - a.x, by = b.y - a.y;
            const float ab = std::hypot(bx, by);
            if (ab < 10) continue;
            for (size_t k = j + 1; k < patterns.size(); ++k) {
                const auto& c = patterns[k];
                if (i == k || a.inverted != c.inverted) continue;
                const float cx = c.x - a.x, cy = c.y - a.y;
                const float ac = std::hypot(cx, cy);
                if (ac < 10) continue;
                const float dot = std::abs((bx * cx + by * cy) / (ab * ac));
                const float ratio = std::abs(ab - ac) / std::max(ab, ac);
                if (dot > 0.3f || ratio > 0.25f) continue;
                const float pitch = (a.module_size + b.module_size + c.module_size) / 3;
                const float spread = std::max({std::abs(a.module_size - pitch),
                    std::abs(b.module_size - pitch), std::abs(c.module_size - pitch)}) / pitch;
                if (spread > 0.3f) continue;
                const float estimated = 7 + (ab + ac) / (2 * pitch);
                if (estimated < 18 || estimated > 180) continue;
                const int version = std::clamp(static_cast<int>(std::round((estimated - 17) / 4)), 1, 40);
                const int dim = DimensionForVersion(version);
                const bool clockwise = bx * cy > by * cx;
                out.push_back({i, clockwise ? j : k, clockwise ? k : j, dim,
                               dot + ratio + spread + 0.05f * std::abs(dim - estimated)});
            }
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.error < b.error; });
    return out;
}

QrResult SampleSymbol(const GrayImage& binary, const FinderCandidate& tl,
                      const FinderCandidate& tr, const FinderCandidate& bl, int dim) {
    const float pitch = (tl.module_size + tr.module_size + bl.module_size) / 3;
    const int radius = pitch < 3.5f ? 0 : std::min(4, static_cast<int>(std::round(pitch / 4)));
    auto project = [&](float x, float y) -> Point2f {
        const float u = (x - 3) / (dim - 7), v = (y - 3) / (dim - 7);
        return {tl.x + u * (tr.x - tl.x) + v * (bl.x - tl.x),
                tl.y + u * (tr.y - tl.y) + v * (bl.y - tl.y)};
    };
    std::vector<uint8_t> grid(static_cast<size_t>(dim) * dim);
    for (int y = 0; y < dim; ++y) {
        for (int x = 0; x < dim; ++x) {
            const auto p = project(x, y);
            const int px = static_cast<int>(std::lround(p.x)), py = static_cast<int>(std::lround(p.y));
            int count = 0;
            for (int j = -radius; j <= radius; ++j) {
                for (int i = -radius; i <= radius; ++i) {
                    if ((binary.AtClamped(px + i, py + j) == 0) != tl.inverted) ++count;
                }
            }
            // Artistic modules may cover only the center of the sample.
            grid[static_cast<size_t>(y) * dim + x] = count * 10 >= (2 * radius + 1) * (2 * radius + 1);
        }
    }
    auto result = DecodeQrGrid(grid, dim);
    if (result.valid) {
        result.inverted ^= tl.inverted;
        const float end = dim - 0.5f;
        const Point2f corners[] = {project(-0.5f, -0.5f), project(end, -0.5f),
                                   project(end, end), project(-0.5f, end)};
        for (int i = 0; i < 4; ++i) {
            result.corners[i][0] = corners[i].x;
            result.corners[i][1] = corners[i].y;
        }
    }
    return result;
}

}  // namespace

std::vector<QrResult> DecodeQrMulti(const GrayImage& src, size_t limit) {
    if (!src.Valid() || limit == 0) return {};
    limit = std::min<size_t>(limit, 16);
    const auto binary = HybridBinarize(src);
    const auto patterns = FindPatterns(binary);
    std::vector<bool> used(patterns.size());
    std::vector<QrResult> results;
    int attempts = 0;
    for (const auto& t : FindTriplets(patterns)) {
        if (used[t.tl] || used[t.tr] || used[t.bl]) continue;
        if (++attempts > 64) break;
        auto r = SampleSymbol(binary, patterns[t.tl], patterns[t.tr], patterns[t.bl], t.dimension);
        if (!r.valid) continue;
        used[t.tl] = used[t.tr] = used[t.bl] = true;
        results.push_back(std::move(r));
        if (results.size() == limit) break;
    }
    return results;
}

QrResult DecodeQr(const GrayImage& src) {
    auto results = DecodeQrMulti(src, 1);
    if (!results.empty()) return std::move(results.front());
    QrResult result;
    result.error = src.Valid() ? "no QR code found" : "invalid image";
    return result;
}

QrResult DecodeQrGrid(const std::vector<uint8_t>& modules, int dimension) {
    if (dimension < 21 || dimension > 177 || dimension % 4 != 1 ||
        modules.size() < static_cast<size_t>(dimension * dimension)) {
        QrResult result;
        result.error = "invalid QR grid dimensions";
        return result;
    }
    std::vector<uint8_t> grid(modules.begin(), modules.begin() + dimension * dimension);
    auto result = DecodeQrGridNormal(grid, dimension);
    if (result.valid) return result;
    for (int attempt = 1; attempt <= 3; ++attempt) {
        if (attempt == 2) {
            for (int y = 0; y < dimension; ++y) {
                for (int x = 0; x < y; ++x) std::swap(grid[y * dimension + x], grid[x * dimension + y]);
            }
        } else {
            for (auto& bit : grid) bit = !bit;
        }
        auto retry = DecodeQrGridNormal(grid, dimension);
        if (retry.valid) {
            retry.mirrored = attempt >= 2;
            retry.inverted = attempt != 3;
            return retry;
        }
    }
    return result;
}

}  // namespace XER::MVE
