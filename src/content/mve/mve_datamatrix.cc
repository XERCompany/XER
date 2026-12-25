#include "mve_datamatrix.h"

#include "mve_preprocess.h"

#include <cmath>
#include "mve_reed_solomon.h"

#include <algorithm>

namespace XER::MVE {
namespace {

// ECC200 square-symbol table: symbol size, data-region size, ecc per block,
// blocks of (count, data codewords). Rectangular symbols are out of scope.
// Rows mirror ISO 16022 Table 7 / zxing Version.java (square entries).
struct DmVersion {
    int symbol;            // modules per side, finder included
    int data_region;       // data modules per region side
    int ecc_per_block;
    int count[2];          // block counts per group
    int data[2];           // data codewords per block in the group
    int groups;
};
constexpr DmVersion kVersions[] = {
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

const DmVersion* FindVersion(int symbol) {
    for (const auto& v : kVersions) {
        if (v.symbol == symbol) return &v;
    }
    return nullptr;
}

// Strip the finder/timing borders and assemble the pure data mapping
// matrix. Small symbols are one region; larger tile regions in a grid
// separated by alignment rows/columns.
std::vector<uint8_t> ExtractMapping(const std::vector<uint8_t>& modules,
                                    int rows, int cols, const DmVersion& ver,
                                    int* map_rows, int* map_cols) {
    const int region_stride = ver.data_region + 2;   // + timing/finder row/col
    const int regions_y = rows / region_stride;
    const int regions_x = cols / region_stride;
    *map_rows = regions_y * ver.data_region;
    *map_cols = regions_x * ver.data_region;
    std::vector<uint8_t> map(static_cast<size_t>(*map_rows) * *map_cols, 0);
    for (int ry = 0; ry < regions_y; ++ry) {
        for (int rx = 0; rx < regions_x; ++rx) {
            // +1 skips the solid finder row/column of the region.
            const int oy = ry * region_stride + 1;
            const int ox = rx * region_stride + 1;
            for (int y = 0; y < ver.data_region; ++y) {
                for (int x = 0; x < ver.data_region; ++x) {
                    map[static_cast<size_t>(ry * ver.data_region + y) * *map_cols +
                        rx * ver.data_region + x] =
                        modules[static_cast<size_t>(oy + y) * cols + ox + x];
                }
            }
        }
    }
    return map;
}

// Port of zxing's BitMatrixParser — boundary-wrapping module read against
// the mapping matrix, marking modules consumed in the utah traversal.
struct Placement {
    const std::vector<uint8_t>& map;
    std::vector<uint8_t> visited;
    int rows, cols;

    int ReadModule(int row, int col) {
        if (row < 0) {
            row += rows;
            col += 4 - ((rows + 4) & 0x07);
        }
        if (col < 0) {
            col += cols;
            row += 4 - ((cols + 4) & 0x07);
        }
        if (row >= rows) row -= rows;
        visited[static_cast<size_t>(row) * cols + col] = 1;
        return map[static_cast<size_t>(row) * cols + col];
    }
    bool Visited(int row, int col) const {
        if (row < 0 || col < 0 || row >= rows || col >= cols) return true;
        return visited[static_cast<size_t>(row) * cols + col] != 0;
    }
    int Utah(int row, int col) {
        int v = 0;
        v = (v << 1) | ReadModule(row - 2, col - 2);
        v = (v << 1) | ReadModule(row - 2, col - 1);
        v = (v << 1) | ReadModule(row - 1, col - 2);
        v = (v << 1) | ReadModule(row - 1, col - 1);
        v = (v << 1) | ReadModule(row - 1, col);
        v = (v << 1) | ReadModule(row, col - 2);
        v = (v << 1) | ReadModule(row, col - 1);
        v = (v << 1) | ReadModule(row, col);
        return v;
    }
    int Corner1() {
        int v = 0;
        v = (v << 1) | ReadModule(rows - 1, 0);
        v = (v << 1) | ReadModule(rows - 1, 1);
        v = (v << 1) | ReadModule(rows - 1, 2);
        v = (v << 1) | ReadModule(0, cols - 2);
        v = (v << 1) | ReadModule(0, cols - 1);
        v = (v << 1) | ReadModule(1, cols - 1);
        v = (v << 1) | ReadModule(2, cols - 1);
        v = (v << 1) | ReadModule(3, cols - 1);
        return v;
    }
    int Corner2() {
        int v = 0;
        v = (v << 1) | ReadModule(rows - 3, 0);
        v = (v << 1) | ReadModule(rows - 2, 0);
        v = (v << 1) | ReadModule(rows - 1, 0);
        v = (v << 1) | ReadModule(0, cols - 4);
        v = (v << 1) | ReadModule(0, cols - 3);
        v = (v << 1) | ReadModule(0, cols - 2);
        v = (v << 1) | ReadModule(0, cols - 1);
        v = (v << 1) | ReadModule(1, cols - 1);
        return v;
    }
    int Corner3() {
        int v = 0;
        v = (v << 1) | ReadModule(rows - 1, 0);
        v = (v << 1) | ReadModule(rows - 1, cols - 1);
        v = (v << 1) | ReadModule(0, cols - 3);
        v = (v << 1) | ReadModule(0, cols - 2);
        v = (v << 1) | ReadModule(0, cols - 1);
        v = (v << 1) | ReadModule(1, cols - 3);
        v = (v << 1) | ReadModule(1, cols - 2);
        v = (v << 1) | ReadModule(1, cols - 1);
        return v;
    }
    // ISO 16022 Figure F.6 — distinct from Corner3: the left column trio
    // rows-3..rows-1 at col 0, then the bottom-right L.
    int Corner4() {
        int v = 0;
        v = (v << 1) | ReadModule(rows - 3, 0);
        v = (v << 1) | ReadModule(rows - 2, 0);
        v = (v << 1) | ReadModule(rows - 1, 0);
        v = (v << 1) | ReadModule(0, cols - 2);
        v = (v << 1) | ReadModule(0, cols - 1);
        v = (v << 1) | ReadModule(1, cols - 1);
        v = (v << 1) | ReadModule(2, cols - 1);
        v = (v << 1) | ReadModule(3, cols - 1);
        return v;
    }
};

std::vector<uint8_t> ReadCodewords(const std::vector<uint8_t>& map,
                                   int rows, int cols, int total) {
    Placement p{map, std::vector<uint8_t>(map.size(), 0), rows, cols};
    std::vector<uint8_t> out;
    out.reserve(total);
    int row = 4, col = 0;
    bool c1 = false, c2 = false, c3 = false, c4 = false;
    const int guard = total * 8 + 64;
    int steps = 0;
    while ((row < rows || col < cols) &&
           static_cast<int>(out.size()) < total && steps < guard) {
        ++steps;
        if (row == rows && col == 0 && !c1) {
            out.push_back(static_cast<uint8_t>(p.Corner1()));
            row -= 2; col += 2; c1 = true;
        } else if (row == rows - 2 && col == 0 && (cols & 0x03) != 0 && !c2) {
            out.push_back(static_cast<uint8_t>(p.Corner2()));
            row -= 2; col += 2; c2 = true;
        } else if (row == rows + 4 && col == 2 && (cols & 0x07) == 0 && !c3) {
            out.push_back(static_cast<uint8_t>(p.Corner3()));
            row -= 2; col += 2; c3 = true;
        } else if (row == rows - 2 && col == 0 && (cols & 0x07) == 4 && !c4) {
            out.push_back(static_cast<uint8_t>(p.Corner4()));
            row -= 2; col += 2; c4 = true;
        } else {
            do {
                if (row < rows && col >= 0 && !p.Visited(row, col)) {
                    out.push_back(static_cast<uint8_t>(p.Utah(row, col)));
                }
                row -= 2; col += 2;
            } while (row >= 0 && col < cols);
            row += 1; col += 3;
            do {
                if (row >= 0 && col < cols && !p.Visited(row, col)) {
                    out.push_back(static_cast<uint8_t>(p.Utah(row, col)));
                }
                row += 2; col -= 2;
            } while (row < rows && col >= 0);
            row += 3; col += 1;
        }
    }
    out.resize(std::min(out.size(), static_cast<size_t>(total)));
    return out;
}

// ASCII encodation decode (ISO 16022 5.2.3): digit pairs in 130..199,
// codewords 1..128 map to char+1, 129 is the pad, 235 upper-shifts into
// extended ASCII, FNC1 surfaces as the GS separator. Other scheme latches
// end the string rather than emit garbage — full C40/Text/X12/EDIFACT/
// Base256 decoding is a documented follow-up.
std::string DecodeAscii(const std::vector<uint8_t>& data) {
    std::string out;
    for (size_t i = 0; i < data.size(); ++i) {
        const int cw = data[i];
        if (cw == 129) break;                       // pad
        if (cw >= 130 && cw <= 229) {               // digit pair
            const int val = cw - 130;
            out += static_cast<char>('0' + val / 10);
            out += static_cast<char>('0' + val % 10);
        } else if (cw >= 1 && cw <= 128) {
            out += static_cast<char>(cw - 1);
        } else if (cw == 235 && i + 1 < data.size()) {
            out += static_cast<char>(data[++i] + 127);
        } else if (cw == 236 || cw == 237) {
            out += static_cast<char>(29);           // FNC1 as GS
        } else {
            break;   // latch into another encodation scheme
        }
    }
    return out;
}

}  // namespace

DataMatrixResult DecodeDataMatrixGrid(const std::vector<uint8_t>& modules,
                                      int rows, int cols) {
    DataMatrixResult result;
    result.rows = rows;
    result.cols = cols;
    if (rows != cols || rows < 10 ||
        static_cast<size_t>(rows) * cols > modules.size()) {
        result.error = "unsupported grid shape";
        return result;
    }
    const DmVersion* ver = FindVersion(rows);
    if (ver == nullptr) {
        result.error = "unsupported symbol size";
        return result;
    }
    int map_rows = 0, map_cols = 0;
    const auto map =
        ExtractMapping(modules, rows, cols, *ver, &map_rows, &map_cols);

    const int total_blocks = ver->count[0] + ver->count[1];
    int total_data = 0, total_cw = 0;
    for (int g = 0; g < ver->groups; ++g) {
        total_data += ver->count[g] * ver->data[g];
        total_cw += ver->count[g] * (ver->data[g] + ver->ecc_per_block);
    }
    auto codewords = ReadCodewords(map, map_rows, map_cols, total_cw);
    if (static_cast<int>(codewords.size()) < total_cw) {
        result.error = "codeword traversal incomplete";
        return result;
    }

    // Deinterleave per ISO 16022: data codewords distribute round-robin
    // across blocks first, ecc codewords round-robin second. Single-block
    // symbols (through 48x48) collapse to the identity either way.
    std::vector<std::vector<uint8_t>> blocks(total_blocks);
    std::vector<int> data_lens(total_blocks);
    int bi = 0;
    for (int g = 0; g < ver->groups; ++g) {
        for (int b = 0; b < ver->count[g]; ++b, ++bi) {
            data_lens[bi] = ver->data[g];
            blocks[bi].assign(static_cast<size_t>(ver->data[g] + ver->ecc_per_block), 0);
        }
    }
    int idx = 0;
    const int max_data = *std::max_element(data_lens.begin(), data_lens.end());
    for (int i = 0; i < max_data && idx < total_cw; ++i) {
        for (int b = 0; b < total_blocks; ++b) {
            if (i < data_lens[b] && idx < total_cw) {
                blocks[b][static_cast<size_t>(i)] = codewords[idx++];
            }
        }
    }
    for (int i = 0; i < ver->ecc_per_block && idx < total_cw; ++i) {
        for (int b = 0; b < total_blocks; ++b) {
            if (idx < total_cw) {
                blocks[b][static_cast<size_t>(data_lens[b] + i)] = codewords[idx++];
            }
        }
    }

    // ECC200 arithmetic: GF(256) mod 0x12D, generator roots alpha^1..
    GaloisField256 gf(0x12D);
    std::vector<uint8_t> data_out;
    for (int b = 0; b < total_blocks; ++b) {
        if (!ReedSolomonCorrect(gf, blocks[b].data(), data_lens[b] + ver->ecc_per_block,
                                ver->ecc_per_block, 1)) {
            result.error = "reed-solomon correction failed";
            return result;
        }
        data_out.insert(data_out.end(), blocks[b].begin(),
                        blocks[b].begin() + data_lens[b]);
    }
    data_out.resize(std::min(data_out.size(), static_cast<size_t>(total_data)));

    result.text = DecodeAscii(data_out);
    result.valid = !result.text.empty();
    if (!result.valid) result.error = "empty or non-ascii payload";
    return result;
}

namespace {

// Axis-aligned finder localization for screen-rendered symbols (the video
// capture use case): the solid L border gives candidate corners, the dashed
// timing edges give the module count and pitch. Rotation/perspective
// recovery is a documented follow-up — the grid path is perspective-free.
struct Candidate {
    int x0 = 0;        // left edge column of the symbol grid
    int ytop = 0;      // top row of the symbol grid
    int height = 0;    // exact pixel height from the solid left edge
    int width = 0;     // solid bottom edge run length in pixels
    int transitions = 0;   // timing alternations counted on the right edge
};

// Locate ECC200 L-shaped finder patterns: a solid horizontal dark edge with
// a solid vertical dark edge rising from its left end. The solid edges give
// exact geometry; the dashed timing edge on the right only needs to yield
// the approximate module count, refined by decode attempts in the caller.
std::vector<Candidate> FindCandidates(const GrayImage& binary) {
    std::vector<Candidate> out;
    const int w = binary.width, h = binary.height;
    auto dark = [&](int x, int y) {
        return binary.pixels[static_cast<size_t>(y) * w + x] == 0;
    };
    const int step = std::max(1, h / 720);
    for (int y = 2; y < h - 2; y += step) {
        int x = 0;
        while (x < w) {
            while (x < w && !dark(x, y)) ++x;
            const int run_start = x;
            while (x < w && dark(x, y)) ++x;
            const int run = x - run_start;
            if (run < 20) continue;   // at least 10 modules at 2px each
            const int lx = run_start;
            // The vertical edge must rise square-ish from the left end.
            int up = 0;
            for (int yy = y - 1; yy >= 0 && dark(lx, yy); --yy) ++up;
            int down = 0;
            for (int yy = y + 1; yy < h && dark(lx, yy); ++yy) ++down;
            const int height = up + down + 1;
            if (height < run / 2) continue;      // L corner must be square-ish
            if (run > height * 2) continue;      // and not a thin horizontal line
            // Timing alternations on the right edge over the exact height.
            const int ytop = y - up;
            const int ybot = y + down;
            const int rx = run_start + run - 1;
            int transitions = 0;
            bool prev = dark(rx, ybot);
            for (int yy = ybot - 1; yy >= ytop; --yy) {
                const bool cur = dark(rx, yy);
                if (cur != prev) ++transitions;
                prev = cur;
            }
            if (transitions < 7) continue;   // smallest symbol is 10x10
            out.push_back({lx, ytop, height, run, transitions});
            x = run_start + run;
        }
    }
    return out;
}

// Sample the full module grid (finder included) for a module count guess.
std::vector<uint8_t> SampleGrid(const GrayImage& binary, const Candidate& c,
                                int modules, float pitch) {
    std::vector<uint8_t> grid(static_cast<size_t>(modules) * modules, 0);
    const int w = binary.width, h = binary.height;
    for (int gy = 0; gy < modules; ++gy) {
        for (int gx = 0; gx < modules; ++gx) {
            const int px = c.x0 + static_cast<int>((gx + 0.5f) * pitch);
            const int py = c.ytop + static_cast<int>((gy + 0.5f) * pitch);
            if (px < 0 || py < 0 || px >= w || py >= h) continue;
            grid[static_cast<size_t>(gy) * modules + gx] =
                binary.pixels[static_cast<size_t>(py) * w + px] == 0 ? 1 : 0;
        }
    }
    return grid;
}

}  // namespace

DataMatrixResult DecodeDataMatrix(const GrayImage& src) {
    DataMatrixResult result;
    if (!src.Valid()) {
        result.error = "invalid image";
        return result;
    }
    const auto binary = HybridBinarize(src);
    int attempts = 0;
    for (const auto& cand : FindCandidates(binary)) {
        if (++attempts > 16) break;
        // The timing edge alternates once per module row; the solid bottom
        // row can absorb one boundary, so the true module count is within a
        // small window of the transition count. Try the even counts near it
        // — a wrong guess fails decode cheaply, the right one verifies.
        int guesses[5];
        int n_guesses = 0;
        for (int delta = 1; delta <= 3 && n_guesses < 5; ++delta) {
            for (int sign = 0; sign < 2 && n_guesses < 5; ++sign) {
                int m = cand.transitions + 1 + (sign == 0 ? delta - 1 : -delta);
                m += m & 1;   // ECC200 square sizes are even
                if (m < 10 || m > 144) continue;
                bool dup = false;
                for (int k = 0; k < n_guesses; ++k) dup |= guesses[k] == m;
                if (!dup) guesses[n_guesses++] = m;
            }
        }
        for (int gi = 0; gi < n_guesses; ++gi) {
            const int m = guesses[gi];
            const float pitch = static_cast<float>(cand.height) / m;
            if (pitch < 1.5f) continue;
            // Width/height must agree for a square symbol within a module.
            if (std::abs(cand.width - cand.height) > pitch * 1.5f) continue;
            auto grid = SampleGrid(binary, cand, m, pitch);
            for (int polarity = 0; polarity < 2; ++polarity) {
                result = DecodeDataMatrixGrid(grid, m, m);
                if (result.valid) {
                    for (int k = 0; k < 4; ++k) {
                        result.corners[k][0] = cand.x0 + (k == 1 || k == 2 ? m * pitch : 0.f);
                        result.corners[k][1] = cand.ytop + (k >= 2 ? m * pitch : 0.f);
                    }
                    return result;
                }
                for (auto& bit : grid) bit = !bit;   // retry inverted
            }
        }
    }
    result.valid = false;
    result.error = "no data matrix found";
    return result;
}

}  // namespace XER::MVE
