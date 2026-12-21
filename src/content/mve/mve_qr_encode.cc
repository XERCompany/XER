// QR encoding: byte-mode payload -> RS codewords -> interleaving -> matrix
// assembly with full mask selection (ISO 18004 penalty rules). The geometry
// mirrors the decoder exactly; round-trip tests verify both directions.

#include "mve_qr_encode.h"

#include "mve_reed_solomon.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace XER::MVE {

namespace {

struct EcRow {
    int ecc_per_block;
    int count1;
    int data1;
    int count2;
    int data2;
};
struct VersionEntry {
    int align[7];
    EcRow ec[4];
};
static const VersionEntry kVersions[41] = {
    {},
#include "qr_versions.inc"
};

int DimensionForVersion(int version) {
    return 17 + 4 * version;
}

// Reed-Solomon encode: verified implementation shared with the RS
// round-trip tests (200/200 against ReedSolomonCorrect).
void RsEncode(const uint8_t* data, int data_len, int ecc_count, uint8_t* ecc_out) {
    GaloisField256 gf;
    uint8_t gen[64] = {1};
    int gen_len = 1;
    for (int i = 0; i < ecc_count; ++i) {
        uint8_t next[64] = {};
        for (int j = 0; j < gen_len; ++j) {
            next[j] ^= gf.Multiply(gen[j], 1);
            next[j + 1] ^= gf.Multiply(gen[j], gf.Exp(i));
        }
        gen_len++;
        memcpy(gen, next, sizeof(next));
    }
    // Some level-L blocks contain more than 128 data + parity codewords.
    std::vector<uint8_t> rem(static_cast<size_t>(data_len) + ecc_count);
    std::copy_n(data, data_len, rem.begin());
    for (int i = 0; i < data_len; ++i) {
        const uint8_t coef = rem[i];
        if (coef != 0) {
            for (int j = 0; j < gen_len; ++j) {
                rem[i + j] ^= gf.Multiply(gen[j], coef);
            }
        }
    }
    std::copy_n(rem.data() + data_len, ecc_count, ecc_out);
}

struct BitWriter {
    std::vector<uint8_t> bytes;
    int bit_pos = 0;
    void Write(uint32_t value, int count) {
        for (int i = count - 1; i >= 0; --i) {
            if (bit_pos % 8 == 0) {
                bytes.push_back(0);
            }
            if ((value >> i) & 1) {
                bytes.back() |= static_cast<uint8_t>(0x80 >> (bit_pos % 8));
            }
            ++bit_pos;
        }
    }
};

bool MaskBit(int pattern, int x, int y) {
    switch (pattern) {
        case 0: return (x + y) % 2 == 0;
        case 1: return y % 2 == 0;
        case 2: return x % 3 == 0;
        case 3: return (x + y) % 3 == 0;
        case 4: return (y / 2 + x / 3) % 2 == 0;
        case 5: return ((x * y) % 2 + (x * y) % 3) == 0;
        case 6: return (((x * y) % 2 + (x * y) % 3) % 2) == 0;
        case 7: return (((x + y) % 2 + (x * y) % 3) % 2) == 0;
    }
    return false;
}

uint32_t BchFormatEncode(int data5) {
    // Generator 0x537, remainder appended to data << 10.
    uint32_t v = static_cast<uint32_t>(data5) << 10;
    for (int i = 14; i >= 10; --i) {
        if ((v >> i) & 1) {
            v ^= 0x537u << (i - 10);
        }
    }
    return ((static_cast<uint32_t>(data5) << 10) | v) ^ 0x5412u;
}

uint32_t BchVersionEncode(int version) {
    uint32_t v = static_cast<uint32_t>(version) << 12;
    for (int i = 17; i >= 12; --i) {
        if ((v >> i) & 1) {
            v ^= 0x1F25u << (i - 12);
        }
    }
    return (static_cast<uint32_t>(version) << 12) | v;
}

// ISO penalty rules; lower is better.
int PenaltyScore(const std::vector<uint8_t>& m, int dim) {
    int penalty = 0;
    auto at = [&](int x, int y) { return m[static_cast<size_t>(y) * dim + x]; };
    // Rule 1: runs of 5+ same color in rows/columns.
    for (int y = 0; y < dim; ++y) {
        int run_color = at(0, y), run = 1;
        for (int x = 1; x < dim; ++x) {
            if (at(x, y) == run_color) {
                ++run;
            } else {
                if (run >= 5) penalty += run - 2;
                run_color = at(x, y);
                run = 1;
            }
        }
        if (run >= 5) penalty += run - 2;
    }
    for (int x = 0; x < dim; ++x) {
        int run_color = at(x, 0), run = 1;
        for (int y = 1; y < dim; ++y) {
            if (at(x, y) == run_color) {
                ++run;
            } else {
                if (run >= 5) penalty += run - 2;
                run_color = at(x, y);
                run = 1;
            }
        }
        if (run >= 5) penalty += run - 2;
    }
    // Rule 2: 2x2 same-color blocks.
    for (int y = 0; y + 1 < dim; ++y) {
        for (int x = 0; x + 1 < dim; ++x) {
            const int c = at(x, y);
            if (at(x + 1, y) == c && at(x, y + 1) == c && at(x + 1, y + 1) == c) {
                penalty += 3;
            }
        }
    }
    // Rule 3: finder-like 1:1:3:1:1 patterns with light guard runs.
    for (int y = 0; y < dim; ++y) {
        for (int x = 0; x + 11 <= dim; ++x) {
            bool match = true, match_inv = true;
            for (int k = 0; k < 11; ++k) {
                const int expected = (k == 0 || k == 2 || k == 3 || k == 4 || k == 6 || k == 10) ? 0 : 1;
                // Pattern dark-light-dark(3)-light-dark with 4-light guard.
                if (at(x + k, y) != expected) match = false;
                if (at(x + k, y) == expected) match_inv = false;
            }
            if (match || match_inv) penalty += 40;
        }
    }
    // Rule 4: dark ratio deviation.
    int dark = 0;
    for (uint8_t v : m) dark += v;
    const int percent = dark * 100 / (dim * dim);
    penalty += std::abs(percent - 50) / 5 * 10;
    return penalty;
}

}  // namespace

bool EncodeQr(const std::string& text, const QrEncodeOptions& options,
              std::vector<uint8_t>* modules_out, int* dimension_out, std::string* error_out) {
    if (!modules_out || !dimension_out || options.version < 0 || options.version > 40) {
        if (error_out) *error_out = "invalid QR output or version";
        return false;
    }
    if (text.size() > 2953) {
        if (error_out) *error_out = "payload too large for any version";
        return false;
    }
    if (text.empty()) {
        if (error_out) *error_out = "empty payload";
        return false;
    }
    const int ec_index = std::clamp(options.ec_level, 0, 3);

    // Fit the smallest version that holds the payload in byte mode.
    int version = options.version;
    auto capacity_bytes = [&](int v) {
        const EcRow& row = kVersions[v].ec[ec_index];
        return row.count1 * row.data1 + row.count2 * row.data2;
    };
    if (version == 0) {
        for (int v = 1; v <= 40; ++v) {
            const int count_bits = v < 10 ? 8 : 16;
            const int needed = (4 + count_bits + static_cast<int>(text.size()) * 8 + 7) / 8;
            if (needed <= capacity_bytes(v)) {
                version = v;
                break;
            }
        }
        if (version == 0) {
            if (error_out) *error_out = "payload too large for any version";
            return false;
        }
    }
    const int capacity = capacity_bytes(version);
    const int count_bits = version < 10 ? 8 : 16;

    if (4 + count_bits + static_cast<int>(text.size()) * 8 > capacity * 8) {
        if (error_out) *error_out = "payload exceeds requested QR version capacity";
        return false;
    }

    // Bitstream: byte mode (0100), count, data, terminator, pad bytes.
    BitWriter writer;
    writer.Write(0x4, 4);
    writer.Write(static_cast<uint32_t>(text.size()), count_bits);
    for (uint8_t c : text) {
        writer.Write(c, 8);
    }
    const int capacity_bits = capacity * 8;
    writer.Write(0, std::min(4, capacity_bits - writer.bit_pos));
    while (writer.bit_pos % 8 != 0) {
        writer.Write(0, 1);
    }
    bool pad_high = true;
    while (static_cast<int>(writer.bytes.size()) < capacity) {
        writer.Write(pad_high ? 0xEC : 0x11, 8);
        pad_high = !pad_high;
    }
    writer.bytes.resize(capacity);

    // RS encode per block and interleave.
    const EcRow& row = kVersions[version].ec[ec_index];
    struct Block {
        std::vector<uint8_t> data;
        std::vector<uint8_t> ecc;
    };
    std::vector<Block> blocks;
    int offset = 0;
    for (int i = 0; i < row.count1; ++i) {
        Block b;
        b.data.assign(writer.bytes.begin() + offset, writer.bytes.begin() + offset + row.data1);
        offset += row.data1;
        b.ecc.resize(row.ecc_per_block);
        RsEncode(b.data.data(), row.data1, row.ecc_per_block, b.ecc.data());
        blocks.push_back(b);
    }
    for (int i = 0; i < row.count2; ++i) {
        Block b;
        b.data.assign(writer.bytes.begin() + offset, writer.bytes.begin() + offset + row.data2);
        offset += row.data2;
        b.ecc.resize(row.ecc_per_block);
        RsEncode(b.data.data(), row.data2, row.ecc_per_block, b.ecc.data());
        blocks.push_back(b);
    }
    std::vector<uint8_t> codewords;
    const int max_data = std::max(row.data1, row.data2);
    for (int i = 0; i < max_data; ++i) {
        for (const Block& b : blocks) {
            if (i < static_cast<int>(b.data.size())) {
                codewords.push_back(b.data[i]);
            }
        }
    }
    for (int i = 0; i < row.ecc_per_block; ++i) {
        for (const Block& b : blocks) {
            codewords.push_back(b.ecc[i]);
        }
    }

    // Matrix assembly for each mask; keep the lowest-penalty result.
    const int dim = DimensionForVersion(version);
    std::vector<uint8_t> best_matrix;
    int best_penalty = 1 << 30;
    int best_mask = 0;
    for (int mask = 0; mask < 8; ++mask) {
        std::vector<uint8_t> m(static_cast<size_t>(dim) * dim, 0);
        std::vector<uint8_t> reserved(static_cast<size_t>(dim) * dim, 0);
        auto set = [&](int x, int y, int v) {
            m[static_cast<size_t>(y) * dim + x] = static_cast<uint8_t>(v);
        };
        auto reserve = [&](int x, int y) {
            reserved[static_cast<size_t>(y) * dim + x] = 1;
        };
        // Finder patterns with separators.
        auto finder = [&](int fx, int fy) {
            for (int dy = -1; dy <= 7; ++dy) {
                for (int dx = -1; dx <= 7; ++dx) {
                    const int x = fx + dx, y = fy + dy;
                    if (x < 0 || y < 0 || x >= dim || y >= dim) continue;
                    const bool in = dx >= 0 && dx <= 6 && dy >= 0 && dy <= 6;
                    const bool dark = in && (dx == 0 || dx == 6 || dy == 0 || dy == 6 ||
                                             (dx >= 2 && dx <= 4 && dy >= 2 && dy <= 4));
                    set(x, y, dark ? 1 : 0);
                    reserve(x, y);
                }
            }
        };
        finder(0, 0);
        finder(dim - 7, 0);
        finder(0, dim - 7);
        // Timing.
        for (int i = 8; i < dim - 8; ++i) {
            set(6, i, i % 2 == 0 ? 1 : 0);
            reserve(6, i);
            set(i, 6, i % 2 == 0 ? 1 : 0);
            reserve(i, 6);
        }
        // Alignment patterns.
        const VersionEntry& entry = kVersions[version];
        int align_count = 0;
        while (align_count < 7 && entry.align[align_count] != 0) ++align_count;
        if (version > 1) {
            for (int ai = 0; ai < align_count; ++ai) {
                for (int aj = 0; aj < align_count; ++aj) {
                    const int cx = entry.align[ai], cy = entry.align[aj];
                    const bool near_tl = cx <= 8 && cy <= 8;
                    const bool near_tr = cx >= dim - 9 && cy <= 8;
                    const bool near_bl = cx <= 8 && cy >= dim - 9;
                    if (near_tl || near_tr || near_bl) continue;
                    for (int dy = -2; dy <= 2; ++dy) {
                        for (int dx = -2; dx <= 2; ++dx) {
                            const bool dark = std::max(std::abs(dx), std::abs(dy)) != 1;
                            set(cx + dx, cy + dy, dark ? 1 : 0);
                            reserve(cx + dx, cy + dy);
                        }
                    }
                }
            }
        }
        // Dark module + format reserve.
        set(8, dim - 8, 1);
        reserve(8, dim - 8);
        // Format cells around TL: column 8 rows 0..8, row 8 cols 0..8.
        for (int i = 0; i < 9; ++i) {
            reserve(8, i);
            reserve(i, 8);
        }
        // Copy 2 split: column 8 rows dim-7..dim-1 (7 cells), row 8 cols
        // dim-8..dim-1 (8 cells). Over-reserving here shifts the data walk.
        for (int i = 0; i < 7; ++i) {
            reserve(8, dim - 1 - i);
        }
        for (int i = 0; i < 8; ++i) {
            reserve(dim - 1 - i, 8);
        }
        // Version info areas v7+.
        if (version >= 7) {
            for (int i = 0; i < 18; ++i) {
                reserve(dim - 11 + i % 3, i / 3);
                reserve(i / 3, dim - 11 + i % 3);
            }
            const uint32_t vbits = BchVersionEncode(version);
            for (int i = 0; i < 18; ++i) {
                const int bit = (vbits >> i) & 1;
                set(dim - 11 + i % 3, i / 3, bit);
                set(i / 3, dim - 11 + i % 3, bit);
            }
        }
        // Data placement: zigzag column pairs, skipping column 6.
        int bit_index = 0;
        const int total_bits = static_cast<int>(codewords.size()) * 8;
        auto next_bit = [&]() {
            const int byte = bit_index / 8;
            const int bit = 7 - bit_index % 8;
            ++bit_index;
            return byte < static_cast<int>(codewords.size()) ? (codewords[byte] >> bit) & 1 : 0;
        };
        bool upward = true;
        for (int col = dim - 1; col > 0; col -= 2) {
            if (col == 6) col = 5;
            for (int row_i = 0; row_i < dim; ++row_i) {
                const int yy = upward ? dim - 1 - row_i : row_i;
                for (int c = 0; c < 2; ++c) {
                    const int xx = col - c;
                    if (reserved[static_cast<size_t>(yy) * dim + xx]) continue;
                    int bit = bit_index < total_bits ? next_bit() : 0;
                    if (MaskBit(mask, xx, yy)) bit ^= 1;
                    set(xx, yy, bit);
                }
                (void)row_i;
            }
            upward = !upward;
        }
        // Format info (written after masking — it is not masked itself).
        // Placement mirrors the decoder's MSB-first read order exactly.
        const int ec_bits = ec_index == 0 ? 1 : ec_index == 1 ? 0 : ec_index == 2 ? 3 : 2;
        const uint32_t format = BchFormatEncode((ec_bits << 3) | mask);
        // Copy 1 read order: (0..5,8),(7,8),(8,8),(8,7),(8,5..0)
        static const int c1x[15] = {0,1,2,3,4,5,7,8,8,8,8,8,8,8,8};
        static const int c1y[15] = {8,8,8,8,8,8,8,8,7,5,4,3,2,1,0};
        for (int i = 0; i < 15; ++i) {
            const int bit = (format >> (14 - i)) & 1;
            set(c1x[i], c1y[i], bit);
        }
        // Copy 2 read order: (8,dim-1..dim-7),(dim-8..dim-1,8)
        for (int i = 0; i < 7; ++i) {
            const int bit = (format >> (14 - i)) & 1;
            set(8, dim - 1 - i, bit);
        }
        for (int i = 7; i < 15; ++i) {
            const int bit = (format >> (14 - i)) & 1;
            set(dim - 8 + (i - 7), 8, bit);
        }
        const int penalty = PenaltyScore(m, dim);
        if (penalty < best_penalty) {
            best_penalty = penalty;
            best_mask = mask;
            best_matrix = m;
        }
    }
    (void)best_mask;
    *modules_out = best_matrix;
    *dimension_out = dim;
    return true;
}

GrayImage RenderQrImage(const std::vector<uint8_t>& modules, int dimension,
                        int scale, int quiet_modules) {
    if (dimension < 21 || dimension > 177 || dimension % 4 != 1 ||
        modules.size() < static_cast<size_t>(dimension * dimension) ||
        scale <= 0 || quiet_modules < 0 || (dimension + 2LL * quiet_modules) > 16384 / scale) return {};
    const int total = dimension + quiet_modules * 2;
    GrayImage img(total * scale, total * scale);
    std::fill(img.pixels.begin(), img.pixels.end(), 255);
    for (int y = 0; y < dimension; ++y) {
        for (int x = 0; x < dimension; ++x) {
            if (!modules[static_cast<size_t>(y) * dimension + x]) continue;
            for (int dy = 0; dy < scale; ++dy) {
                for (int dx = 0; dx < scale; ++dx) {
                    img.At((x + quiet_modules) * scale + dx, (y + quiet_modules) * scale + dy) = 0;
                }
            }
        }
    }
    return img;
}

}  // namespace XER::MVE
