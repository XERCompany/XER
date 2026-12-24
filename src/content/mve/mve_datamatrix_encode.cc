#include "mve_datamatrix_encode.h"

#include "mve_reed_solomon.h"

#include <algorithm>

namespace XER::MVE {
namespace {

// Same table as the decoder — the encoder picks the smallest fitting symbol.
struct DmVersion {
    int symbol;
    int data_region;
    int ecc_per_block;
    int count[2];
    int data[2];
    int groups;
};
const DmVersion kDmVersions[] = {
    {10, 8, 5, {1, 0}, {3, 0}, 1},
    {12, 10, 7, {1, 0}, {5, 0}, 1},
    {14, 12, 10, {1, 0}, {8, 0}, 1},
    {16, 14, 12, {1, 0}, {12, 0}, 1},
    {18, 16, 14, {1, 0}, {18, 0}, 1},
    {20, 18, 18, {1, 0}, {22, 0}, 1},
    {22, 20, 20, {1, 0}, {30, 0}, 1},
    {24, 22, 24, {1, 0}, {36, 0}, 1},
    {26, 24, 28, {1, 0}, {44, 0}, 1},
    {32, 14, 36, {1, 0}, {62, 0}, 1},
    {36, 16, 42, {1, 0}, {86, 0}, 1},
    {40, 18, 48, {1, 0}, {114, 0}, 1},
    {44, 20, 56, {1, 0}, {144, 0}, 1},
    {48, 22, 68, {1, 0}, {174, 0}, 1},
    {52, 24, 42, {2, 0}, {102, 0}, 1},
    {64, 14, 56, {2, 0}, {140, 0}, 1},
    {72, 16, 36, {4, 0}, {92, 0}, 1},
    {80, 18, 48, {4, 0}, {114, 0}, 1},
    {88, 20, 56, {4, 0}, {144, 0}, 1},
    {96, 22, 68, {4, 0}, {174, 0}, 1},
    {104, 24, 56, {6, 0}, {136, 0}, 1},
    {120, 18, 68, {6, 0}, {175, 0}, 1},
    {132, 20, 62, {8, 0}, {163, 0}, 1},
    {144, 22, 62, {8, 2}, {156, 155}, 2},
};

int TotalData(const DmVersion& v) {
    int n = 0;
    for (int g = 0; g < v.groups; ++g) n += v.count[g] * v.data[g];
    return n;
}

// ASCII encodation (ISO 16022 5.2.3): digit pairs 00..99 -> cw 130..199,
// byte c -> cw c+1. Padding: first pad cw 129, pads in later positions use
// the pseudo-random rule — position is the 1-based codeword index.
std::vector<uint8_t> AsciiEncode(const std::string& text, int capacity) {
    std::vector<uint8_t> out;
    size_t i = 0;
    while (i < text.size()) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (c >= '0' && c <= '9' && i + 1 < text.size() &&
            text[i + 1] >= '0' && text[i + 1] <= '9') {
            out.push_back(static_cast<uint8_t>(130 + (c - '0') * 10 + (text[i + 1] - '0')));
            i += 2;
        } else {
            if (c > 127) return {};   // extended ascii unsupported in encode v1
            out.push_back(static_cast<uint8_t>(c + 1));
            ++i;
        }
    }
    if (static_cast<int>(out.size()) > capacity) return {};
    if (static_cast<int>(out.size()) < capacity) {
        out.push_back(129);
        while (static_cast<int>(out.size()) < capacity) {
            const int pos = static_cast<int>(out.size()) + 1;   // 1-based
            int pseudo = ((149 * pos) % 253) + 130;
            if (pseudo > 254) pseudo -= 254;
            out.push_back(static_cast<uint8_t>(pseudo));
        }
    }
    return out;
}

// RS encode over GF(256)/0x12D with generator roots alpha^1..alpha^ecc.
void RsEncodeDm(const GaloisField256& gf, const uint8_t* data, int data_len,
                int ecc_count, uint8_t* ecc_out) {
    // Generator polynomial g(x) = prod(x - alpha^(1+i)), coefficients
    // highest-degree-first (leading 1 first) — matches the data layout.
    std::vector<uint8_t> gen(1, 1);
    for (int i = 0; i < ecc_count; ++i) {
        const uint8_t root = gf.Exp(1 + i);   // base 1
        std::vector<uint8_t> next(gen.size() + 1, 0);
        for (size_t j = 0; j < gen.size(); ++j) {
            next[j] ^= gen[j];                              // x * gen term
            next[j + 1] ^= gf.Multiply(gen[j], root);       // root * gen term
        }
        gen = next;
    }
    // Plain long division of m(x) * x^ecc by g(x) — the remainder is the
    // ecc block. Straightforwardness beats cleverness here: blocks are at
    // most 175 bytes and encoding is never a hot path.
    std::vector<uint8_t> msg(data, data + data_len);
    msg.resize(static_cast<size_t>(data_len) + ecc_count, 0);
    for (int i = 0; i < data_len; ++i) {
        const uint8_t coef = msg[static_cast<size_t>(i)];
        if (coef == 0) continue;
        for (size_t j = 0; j < gen.size(); ++j) {
            msg[static_cast<size_t>(i) + j] ^= gf.Multiply(gen[j], coef);
        }
    }
    std::copy(msg.end() - ecc_count, msg.end(), ecc_out);
}

// Forward utah placement: traverse the identical path the decoder reads
// and write each byte MSB-first into the 8 module positions.
struct Placer {
    std::vector<uint8_t>& map;
    std::vector<uint8_t> visited;
    int rows, cols;

    void WriteModule(int row, int col, int bit) {
        if (row < 0) {
            row += rows;
            col += 4 - ((rows + 4) & 0x07);
        }
        if (col < 0) {
            col += cols;
            row += 4 - ((cols + 4) & 0x07);
        }
        if (row >= rows) row -= rows;
        map[static_cast<size_t>(row) * cols + col] = static_cast<uint8_t>(bit);
        visited[static_cast<size_t>(row) * cols + col] = 1;
    }
    bool Visited(int row, int col) const {
        if (row < 0 || col < 0 || row >= rows || col >= cols) return true;
        return visited[static_cast<size_t>(row) * cols + col] != 0;
    }
    void Utah(int row, int col, uint8_t byte) {
        WriteModule(row - 2, col - 2, (byte >> 7) & 1);
        WriteModule(row - 2, col - 1, (byte >> 6) & 1);
        WriteModule(row - 1, col - 2, (byte >> 5) & 1);
        WriteModule(row - 1, col - 1, (byte >> 4) & 1);
        WriteModule(row - 1, col, (byte >> 3) & 1);
        WriteModule(row, col - 2, (byte >> 2) & 1);
        WriteModule(row, col - 1, (byte >> 1) & 1);
        WriteModule(row, col, byte & 1);
    }
    void Corner1(uint8_t byte) {
        WriteModule(rows - 1, 0, (byte >> 7) & 1);
        WriteModule(rows - 1, 1, (byte >> 6) & 1);
        WriteModule(rows - 1, 2, (byte >> 5) & 1);
        WriteModule(0, cols - 2, (byte >> 4) & 1);
        WriteModule(0, cols - 1, (byte >> 3) & 1);
        WriteModule(1, cols - 1, (byte >> 2) & 1);
        WriteModule(2, cols - 1, (byte >> 1) & 1);
        WriteModule(3, cols - 1, byte & 1);
    }
    void Corner2(uint8_t byte) {
        WriteModule(rows - 3, 0, (byte >> 7) & 1);
        WriteModule(rows - 2, 0, (byte >> 6) & 1);
        WriteModule(rows - 1, 0, (byte >> 5) & 1);
        WriteModule(0, cols - 4, (byte >> 4) & 1);
        WriteModule(0, cols - 3, (byte >> 3) & 1);
        WriteModule(0, cols - 2, (byte >> 2) & 1);
        WriteModule(0, cols - 1, (byte >> 1) & 1);
        WriteModule(1, cols - 1, byte & 1);
    }
    void Corner3(uint8_t byte) {
        WriteModule(rows - 1, 0, (byte >> 7) & 1);
        WriteModule(rows - 1, cols - 1, (byte >> 6) & 1);
        WriteModule(0, cols - 3, (byte >> 5) & 1);
        WriteModule(0, cols - 2, (byte >> 4) & 1);
        WriteModule(0, cols - 1, (byte >> 3) & 1);
        WriteModule(1, cols - 3, (byte >> 2) & 1);
        WriteModule(1, cols - 2, (byte >> 1) & 1);
        WriteModule(1, cols - 1, byte & 1);
    }
    void Corner4(uint8_t byte) {
        WriteModule(rows - 3, 0, (byte >> 7) & 1);
        WriteModule(rows - 2, 0, (byte >> 6) & 1);
        WriteModule(rows - 1, 0, (byte >> 5) & 1);
        WriteModule(0, cols - 2, (byte >> 4) & 1);
        WriteModule(0, cols - 1, (byte >> 3) & 1);
        WriteModule(1, cols - 1, (byte >> 2) & 1);
        WriteModule(2, cols - 1, (byte >> 1) & 1);
        WriteModule(3, cols - 1, byte & 1);
    }
};

void PlaceCodewords(std::vector<uint8_t>& map, int rows, int cols,
                    const std::vector<uint8_t>& codewords) {
    Placer p{map, std::vector<uint8_t>(map.size(), 0), rows, cols};
    size_t idx = 0;
    int row = 4, col = 0;
    bool c1 = false, c2 = false, c3 = false, c4 = false;
    int guard = rows * cols * 4 + 64;
    while ((row < rows || col < cols) && idx < codewords.size() && guard-- > 0) {
        if (row == rows && col == 0 && !c1) {
            p.Corner1(codewords[idx++]); row -= 2; col += 2; c1 = true;
        } else if (row == rows - 2 && col == 0 && (cols & 0x03) != 0 && !c2) {
            p.Corner2(codewords[idx++]); row -= 2; col += 2; c2 = true;
        } else if (row == rows + 4 && col == 2 && (cols & 0x07) == 0 && !c3) {
            p.Corner3(codewords[idx++]); row -= 2; col += 2; c3 = true;
        } else if (row == rows - 2 && col == 0 && (cols & 0x07) == 4 && !c4) {
            p.Corner4(codewords[idx++]); row -= 2; col += 2; c4 = true;
        } else {
            do {
                if (row < rows && col >= 0 && !p.Visited(row, col) && idx < codewords.size()) {
                    p.Utah(row, col, codewords[idx++]);
                }
                row -= 2; col += 2;
            } while (row >= 0 && col < cols);
            row += 1; col += 3;
            do {
                if (row >= 0 && col < cols && !p.Visited(row, col) && idx < codewords.size()) {
                    p.Utah(row, col, codewords[idx++]);
                }
                row += 2; col -= 2;
            } while (row < rows && col >= 0);
            row += 3; col += 1;
        }
    }
}

}  // namespace

bool EncodeDataMatrix(const std::string& text, std::vector<uint8_t>* modules,
                      int* dimension) {
    if (modules == nullptr || dimension == nullptr) return false;
    const DmVersion* ver = nullptr;
    std::vector<uint8_t> data_cw;
    for (const auto& v : kDmVersions) {
        std::vector<uint8_t> cw = AsciiEncode(text, TotalData(v));
        if (!cw.empty() || text.empty()) {
            ver = &v;
            data_cw = std::move(cw);
            break;
        }
    }
    if (ver == nullptr) return false;
    if (text.empty()) return false;   // nothing meaningful to encode

    // Per-block RS over GF(256)/0x12D, then interleave data round-robin
    // first and ecc round-robin second (ISO 16022 multi-block family).
    const int total_blocks = ver->count[0] + ver->count[1];
    std::vector<std::vector<uint8_t>> block_data(total_blocks), block_ecc(total_blocks);
    GaloisField256 gf(0x12D);
    int bi = 0, pos = 0;
    for (int g = 0; g < ver->groups; ++g) {
        for (int b = 0; b < ver->count[g]; ++b, ++bi) {
            const int len = ver->data[g];
            block_data[bi].assign(data_cw.begin() + pos, data_cw.begin() + pos + len);
            pos += len;
            block_ecc[bi].resize(static_cast<size_t>(ver->ecc_per_block));
            RsEncodeDm(gf, block_data[bi].data(), len, ver->ecc_per_block,
                       block_ecc[bi].data());
        }
    }
    std::vector<uint8_t> stream;
    for (int i = 0; i < ver->data[0]; ++i) {
        for (int b = 0; b < total_blocks; ++b) {
            if (i < static_cast<int>(block_data[b].size())) stream.push_back(block_data[b][i]);
        }
    }
    for (int i = 0; i < ver->ecc_per_block; ++i) {
        for (int b = 0; b < total_blocks; ++b) {
            stream.push_back(block_ecc[b][i]);
        }
    }

    // Assemble the tiled mapping matrix, place codewords, then wrap every
    // region in its finder (solid left+bottom) / timing (dashed top+right)
    // border per ISO 16022 6.1.
    const int region_stride = ver->data_region + 2;
    const int regions = ver->symbol / region_stride;
    const int map_dim = regions * ver->data_region;
    std::vector<uint8_t> map(static_cast<size_t>(map_dim) * map_dim, 0);
    PlaceCodewords(map, map_dim, map_dim, stream);

    const int dim = ver->symbol;
    modules->assign(static_cast<size_t>(dim) * dim, 0);
    auto set = [&](int y, int x, int v) {
        (*modules)[static_cast<size_t>(y) * dim + x] = static_cast<uint8_t>(v);
    };
    for (int ry = 0; ry < regions; ++ry) {
        for (int rx = 0; rx < regions; ++rx) {
            const int oy = ry * region_stride, ox = rx * region_stride;
            for (int i = 0; i < region_stride; ++i) {
                set(oy + region_stride - 1, ox + i, 1);   // bottom solid
                set(oy + i, ox, 1);                       // left solid
                set(oy, ox + i, (i % 2 == 0) ? 1 : 0);                    // top timing
                set(oy + i, ox + region_stride - 1, (i % 2 == 0) ? 0 : 1);  // right timing
            }
            for (int y = 0; y < ver->data_region; ++y) {
                for (int x = 0; x < ver->data_region; ++x) {
                    set(oy + 1 + y, ox + 1 + x,
                        map[static_cast<size_t>(ry * ver->data_region + y) * map_dim +
                            rx * ver->data_region + x]);
                }
            }
        }
    }
    *dimension = dim;
    return true;
}

}  // namespace XER::MVE
