#include "mve_qr.h"

#include <cstdio>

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
QrResult DecodeQrGridNormal(const std::vector<uint8_t>& modules, int dimension);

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
    return __builtin_popcount(a ^ b);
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
        const int dist = __builtin_popcount(bits18 ^ static_cast<uint32_t>(BchVersionEncode(v)));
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

QrResult DecodeQrGridNormal(const std::vector<uint8_t>& modules, int dimension) {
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
        // Read version info bits (bottom-left copy): 6 rows x 3 cols at
        // rows dim-11..dim-9, cols 0..5. Bit order MSB-first per column scan.
        // Bottom-left copy: rows dim-11..dim-9, columns 0..5, MSB first
        // reading column by column (bit 17 first at bottom-left corner).
        uint32_t vbits = 0;
        for (int x = 0; x < 6; ++x) {
            for (int y = dimension - 11; y < dimension - 8; ++y) {
                vbits = (vbits << 1) | (m.At(x, y) ? 1u : 0u);
            }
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
        int Read(int n) {
            int v = 0;
            for (int i = 0; i < n; ++i) {
                const size_t byte_idx = bit_pos / 8;
                if (byte_idx >= bytes.size()) {
                    bit_pos += n - i;
                    return v << (n - i);  // pad zeros at end
                }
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
                text += static_cast<char>('0' + v / 10);
                text += static_cast<char>('0' + v % 10);
            } else if (remaining == 1) {
                const int v = reader.Read(4);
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

}  // namespace

QrResult DecodeQr(const GrayImage& src) {
    QrResult result;
    if (!src.Valid()) {
        result.error = "invalid image";
        return result;
    }

    // Binarize adaptively; QR detection is robust to moderate blur.
    GrayImage binary = HybridBinarize(src);

    // Scan rows for finder-pattern candidates using run-length transitions.
    std::vector<FinderCandidate> candidates;
    const int w = src.width;
    const int h = src.height;
    const int row_step = std::max(1, h / 240);  // adaptive scan density
    for (int y = 0; y < h; y += row_step) {
        int runs[5] = {};
        int run_idx = 0;
        bool current_black = binary.At(0, y) == 0;
        int run_len = 0;
        auto flush = [&](int x) {
            (void)x;
            if (run_idx < 5) {
                runs[run_idx++] = run_len;
            } else {
                runs[0] = runs[1];
                runs[1] = runs[2];
                runs[2] = runs[3];
                runs[3] = runs[4];
                runs[4] = run_len;
                int total7 = 0;
                if (MatchFinderRatio(runs, total7)) {
                    // Center of the middle (3-wide) run.
                    const int center_run_len = runs[2];
                    const int end_x = x - 1;
                    const float center_x = end_x - runs[4] - runs[3] - center_run_len / 2.0f;
                    const float module = total7 / 7.0f;
                    // Merge with existing candidate if close.
                    bool merged = false;
                    for (auto& c : candidates) {
                        if (std::abs(c.x - center_x) < module * 2 && std::abs(c.y - y) < module * 2) {
                            c.x = (c.x * c.count + center_x) / (c.count + 1);
                            c.y = (c.y * c.count + y) / (c.count + 1);
                            c.module_size = (c.module_size * c.count + module) / (c.count + 1);
                            c.count++;
                            merged = true;
                            break;
                        }
                    }
                    if (!merged) {
                        candidates.push_back({center_x, static_cast<float>(y), module, 1});
                    }
                }
            }
            run_len = 0;
        };
        for (int x = 0; x < w; ++x) {
            const bool black = binary.At(x, y) == 0;
            if (black == current_black) {
                ++run_len;
            } else {
                flush(x);
                current_black = black;
                run_len = 1;
            }
        }
        flush(w);
    }

    if (candidates.size() < 3) {
        result.error = "fewer than 3 finder patterns";
        return result;
    }

    // Pick the three strongest mutually-consistent candidates: distances
    // TL-TR and TL-BL should be roughly equal.
    std::sort(candidates.begin(), candidates.end(), [](const FinderCandidate& a, const FinderCandidate& b) {
        return a.count > b.count;
    });
    FinderCandidate tl, tr, bl;
    bool found_triplet = false;
    float best_err = 1e30f;
    int max_count = 1;
    for (const auto& c : candidates) {
        max_count = std::max(max_count, c.count);
    }
    std::vector<FinderCandidate> strong;
    for (const auto& c : candidates) {
        if (c.count >= std::max(3, max_count / 4)) {
            strong.push_back(c);
        }
    }
    const size_t limit = std::min(strong.size(), static_cast<size_t>(12));
    for (size_t i = 0; i < limit; ++i) {
        for (size_t j = 0; j < limit; ++j) {
            if (j == i) continue;
            for (size_t k = 0; k < limit; ++k) {
                if (k == i || k == j) continue;
                const FinderCandidate& a = strong[i];
                const FinderCandidate& b = strong[j];
                const FinderCandidate& c = strong[k];
                // a is the corner: check that ab and ac are perpendicular-ish
                // and equidistant.
                const float abx = b.x - a.x, aby = b.y - a.y;
                const float acx = c.x - a.x, acy = c.y - a.y;
                const float lab = std::hypot(abx, aby);
                const float lac = std::hypot(acx, acy);
                if (lab < 10.0f || lac < 10.0f) {
                    continue;
                }
                const float dot = (abx * acx + aby * acy) / (lab * lac);
                if (std::abs(dot) > 0.3f) {
                    continue;  // not perpendicular
                }
                const float ratio_err = std::abs(lab - lac) / std::max(lab, lac);
                if (ratio_err > 0.25f) {
                    continue;
                }
                // Determine orientation: b should be clockwise of c around a.
                const float cross = abx * acy - aby * acx;
                const float mmean = (a.module_size + b.module_size + c.module_size) / 3.0f;
                const float mvar = std::max({std::abs(a.module_size - mmean), std::abs(b.module_size - mmean),
                                             std::abs(c.module_size - mmean)}) / std::max(1.0f, mmean);
                if (mvar > 0.30f) {
                    continue;  // inconsistent scales - not the same symbol
                }
                const float err = ratio_err + std::abs(dot) + mvar;
                if (err < best_err) {
                    best_err = err;
                    tl = a;
                    if (cross > 0) {
                        tr = b;
                        bl = c;
                    } else {
                        tr = c;
                        bl = b;
                    }
                    found_triplet = true;
                }
            }
        }
    }
    if (!found_triplet) {
        result.error = "no consistent finder triplet";
        return result;
    }

    // Module size and dimension estimate.
    const float module = (tl.module_size + tr.module_size + bl.module_size) / 3.0f;
    const float span = std::hypot(tr.x - tl.x, tr.y - tl.y);
    const int dim_estimate = static_cast<int>(std::lround(span / module)) + 7;
    // Dimension must be 17+4v; round to nearest valid.
    int best_dim = 21;
    int best_diff = 1 << 30;
    for (int v = 1; v <= 40; ++v) {
        const int d = DimensionForVersion(v);
        if (std::abs(d - dim_estimate) < best_diff) {
            best_diff = std::abs(d - dim_estimate);
            best_dim = d;
        }
    }
    const int dimension = best_dim;

    // Sample the grid. Module centers in image space are interpolated
    // bilinearly between the finder centers — affine approximation adequate
    // for moderate viewing angles; the bottom-right corner is extrapolated.
    // Finder centers sit at module coords (3.5, 3.5) for TL, (dim-3.5, 3.5)
    // TR, (3.5, dim-3.5) BL.
    std::vector<uint8_t> grid(static_cast<size_t>(dimension) * dimension, 0);
    const float denom = (dimension - 7.0f);
    for (int gy = 0; gy < dimension; ++gy) {
        for (int gx = 0; gx < dimension; ++gx) {
            // Bilinear inverse interpolation of module position.
            const float u = (gx - 3.0f) / denom;
            const float v = (gy - 3.0f) / denom;
            const float ix = (1 - u) * (1 - v) * tl.x + u * (1 - v) * tr.x +
                             (1 - u) * v * bl.x + u * v * (tr.x + bl.x - tl.x);
            const float iy = (1 - u) * (1 - v) * tl.y + u * (1 - v) * tr.y +
                             (1 - u) * v * bl.y + u * v * (tr.y + bl.y - tl.y);
            const int px = static_cast<int>(std::lround(ix));
            const int py = static_cast<int>(std::lround(iy));
            bool dark = false;
            if (px >= 0 && py >= 0 && px < w && py < h) {
                const int radius = std::clamp(static_cast<int>(module * 0.25f), 1, 4);
                int dark_count = 0;
                int total_count = 0;
                for (int oy = -radius; oy <= radius; ++oy) {
                    for (int ox = -radius; ox <= radius; ++ox) {
                        const int sx = px + ox;
                        const int sy = py + oy;
                        if (sx < 0 || sy < 0 || sx >= w || sy >= h) continue;
                        ++total_count;
                        if (binary.At(sx, sy) == 0) ++dark_count;
                    }
                }
                const float density = total_count > 0
                        ? static_cast<float>(dark_count) / static_cast<float>(total_count)
                        : 0.0f;
                dark = density >= 0.10f;
            }
            grid[static_cast<size_t>(gy) * dimension + gx] = dark ? 1 : 0;
        }
    }

    result = DecodeQrGrid(grid, dimension);
    if (result.valid) {
        // Corners of the outer boundary for overlays.
        auto to_image = [&](float gx, float gy, float& ix, float& iy) {
            const float u = (gx - 3.0f) / denom;
            const float v = (gy - 3.0f) / denom;
            ix = (1 - u) * (1 - v) * tl.x + u * (1 - v) * tr.x +
                 (1 - u) * v * bl.x + u * v * (tr.x + bl.x - tl.x);
            iy = (1 - u) * (1 - v) * tl.y + u * (1 - v) * tr.y +
                 (1 - u) * v * bl.y + u * v * (tr.y + bl.y - tl.y);
        };
        to_image(-0.5f, -0.5f, result.corners[0][0], result.corners[0][1]);
        to_image(dimension - 0.5f, -0.5f, result.corners[1][0], result.corners[1][1]);
        to_image(dimension - 0.5f, dimension - 0.5f, result.corners[2][0], result.corners[2][1]);
        to_image(-0.5f, dimension - 0.5f, result.corners[3][0], result.corners[3][1]);
    }
    return result;
}


// Retry with inverted modules: light-on-dark artistic prints scan as
// inverted symbols. zxing-style fallback — attempt the normal decode first.
QrResult DecodeQrGrid(const std::vector<uint8_t>& modules, int dimension) {
    QrResult r = DecodeQrGridNormal(modules, dimension);
    if (r.valid) {
        return r;
    }
    std::vector<uint8_t> inverted(modules.size());
    for (size_t i = 0; i < modules.size(); ++i) {
        inverted[i] = modules[i] ? 0 : 1;
    }
    QrResult ri = DecodeQrGridNormal(inverted, dimension);
    if (ri.valid) {
        return ri;
    }
    return r;  // report the original error
}

}  // namespace XER::MVE
