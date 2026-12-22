#include "mve_inpaint.h"

#include "cuda/mve_cuda.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace XER::MVE {

namespace {

// Seed masked pixels from the nearest boundary ring: multi-pass dilation of
// known colors into the hole so diffusion starts near the solution instead
// of from black.
void SeedFromBoundary(RgbaImage& img, std::vector<uint8_t>& masked) {
    const int w = img.width, h = img.height;
    bool any = true;
    int guard = 0;
    while (any && guard++ < std::max(w, h)) {
        any = false;
        std::vector<uint8_t> newly(masked.size(), 0);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const size_t idx = static_cast<size_t>(y) * w + x;
                if (!masked[idx]) {
                    continue;
                }
                // Average known 4-neighbors; if any exist, adopt and unmask next round.
                int sr = 0, sg = 0, sb = 0, count = 0;
                const int dx[4] = {1, -1, 0, 0};
                const int dy[4] = {0, 0, 1, -1};
                for (int k = 0; k < 4; ++k) {
                    const int nx = x + dx[k], ny = y + dy[k];
                    if (nx < 0 || ny < 0 || nx >= w || ny >= h) {
                        continue;
                    }
                    const size_t nidx = static_cast<size_t>(ny) * w + nx;
                    if (!masked[nidx]) {
                        const uint8_t* px = img.Pixel(nx, ny);
                        sr += px[0];
                        sg += px[1];
                        sb += px[2];
                        ++count;
                    }
                }
                if (count > 0) {
                    uint8_t* px = img.Pixel(x, y);
                    px[0] = static_cast<uint8_t>(sr / count);
                    px[1] = static_cast<uint8_t>(sg / count);
                    px[2] = static_cast<uint8_t>(sb / count);
                    newly[idx] = 1;
                    any = true;
                }
            }
        }
        for (size_t i = 0; i < masked.size(); ++i) {
            if (newly[i]) {
                masked[i] = 0;  // color adopted; but still inside the hole for diffusion
            }
        }
    }
}

}  // namespace

RgbaImage InpaintDiffusion(const RgbaImage& src, const GrayImage& mask, int iterations) {
    RgbaImage out = src;
    if (!src.Valid() || mask.width != src.width || mask.height != src.height) {
        return out;
    }
    const int w = src.width, h = src.height;
    std::vector<uint8_t> hole(static_cast<size_t>(w) * h, 0);
    bool any_hole = false;
    for (size_t i = 0; i < hole.size(); ++i) {
        if (mask.pixels[i] != 0) {
            hole[i] = 1;
            any_hole = true;
        }
    }
    if (!any_hole) {
        return out;
    }
    // Seed interior from boundary inward.
    std::vector<uint8_t> unseeded = hole;
    SeedFromBoundary(out, unseeded);

    // Jacobi-style diffusion restricted to hole pixels: each iteration
    // replaces a hole pixel with the average of its 4-neighbors. Because
    // boundary pixels are fixed, the iteration converges to the harmonic
    // interpolant — the same solution Telea's method approximates.
    // GPU path: the whole Jacobi loop runs on-device when CUDA is present.
    if (Cuda::DiffusionInpaint(out.pixels.data(), hole.data(), w, h, iterations)) {
        return out;
    }
    std::vector<uint8_t> buffer = out.pixels;
    for (int iter = 0; iter < iterations; ++iter) {
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const size_t idx = static_cast<size_t>(y) * w + x;
                if (!hole[idx]) {
                    continue;
                }
                int sr = 0, sg = 0, sb = 0, count = 0;
                const int dx[4] = {1, -1, 0, 0};
                const int dy[4] = {0, 0, 1, -1};
                for (int k = 0; k < 4; ++k) {
                    const int nx = x + dx[k], ny = y + dy[k];
                    if (nx < 0 || ny < 0 || nx >= w || ny >= h) {
                        continue;
                    }
                    const size_t nidx = (static_cast<size_t>(ny) * w + nx) * 4;
                    sr += buffer[nidx];
                    sg += buffer[nidx + 1];
                    sb += buffer[nidx + 2];
                    ++count;
                }
                if (count > 0) {
                    uint8_t* px = out.Pixel(x, y);
                    px[0] = static_cast<uint8_t>(sr / count);
                    px[1] = static_cast<uint8_t>(sg / count);
                    px[2] = static_cast<uint8_t>(sb / count);
                }
            }
        }
        buffer = out.pixels;
    }
    return out;
}

RgbaImage InpaintExemplar(const RgbaImage& src, const GrayImage& mask, int patch_radius) {
    RgbaImage out = src;
    if (!src.Valid() || mask.width != src.width || mask.height != src.height) {
        return out;
    }
    const int w = src.width, h = src.height;
    std::vector<uint8_t> hole(static_cast<size_t>(w) * h);
    for (size_t i = 0; i < hole.size(); ++i) {
        hole[i] = mask.pixels[i] != 0 ? 1 : 0;
    }
    auto is_hole = [&](int x, int y) { return hole[static_cast<size_t>(y) * w + x] != 0; };

    // Fill front iteration: pick the boundary pixel whose window has the most
    // known neighbors, find the best-matching donor window over known pixels
    // only, copy the unknown part. This is a simplified Criminisi fill —
    // no priority gradient term, but order-by-known-count keeps structure
    // propagating inward in the right sequence.
    int remaining = 0;
    for (uint8_t v : hole) {
        remaining += v;
    }
    const int r = patch_radius;
    while (remaining > 0) {
        // Find boundary pixel with max known neighbors.
        int best_x = -1, best_y = -1, best_known = 0;
        for (int y = r; y < h - r && best_known < (2 * r + 1) * (2 * r + 1) - 1; ++y) {
            for (int x = r; x < w - r; ++x) {
                if (!is_hole(x, y)) {
                    continue;
                }
                int known = 0;
                bool touches_known = false;
                for (int dy = -r; dy <= r; ++dy) {
                    for (int dx = -r; dx <= r; ++dx) {
                        if (!is_hole(x + dx, y + dy)) {
                            ++known;
                            touches_known = true;
                        }
                    }
                }
                if (touches_known && known > best_known) {
                    best_known = known;
                    best_x = x;
                    best_y = y;
                }
            }
        }
        if (best_x < 0) {
            break;  // nothing more can be filled (hole fully interior-large)
        }
        // Compare the known part of this window against donor candidates.
        const int stride = std::max(2, r);
        float best_err = std::numeric_limits<float>::max();
        int donor_x = -1, donor_y = -1;
        for (int cy = r; cy < h - r; cy += 1) {
            for (int cx = r; cx < w - r; cx += 1) {
                // Donor window must be entirely known.
                bool clean = true;
                for (int dy = -r; dy <= r && clean; ++dy) {
                    for (int dx = -r; dx <= r && clean; ++dx) {
                        if (is_hole(cx + dx, cy + dy)) {
                            clean = false;
                        }
                    }
                }
                if (!clean) {
                    continue;
                }
                float err = 0.0f;
                int compared = 0;
                for (int dy = -r; dy <= r; ++dy) {
                    for (int dx = -r; dx <= r; ++dx) {
                        if (!is_hole(best_x + dx, best_y + dy)) {
                            const uint8_t* a = out.Pixel(best_x + dx, best_y + dy);
                            const uint8_t* b = out.Pixel(cx + dx, cy + dy);
                            err += std::abs(a[0] - b[0]) + std::abs(a[1] - b[1]) + std::abs(a[2] - b[2]);
                            ++compared;
                        }
                    }
                }
                if (compared > 0) {
                    err /= compared;
                    if (err < best_err) {
                        best_err = err;
                        donor_x = cx;
                        donor_y = cy;
                    }
                }
            }
            (void)stride;
        }
        if (donor_x < 0) {
            // No clean donor anywhere — fall back to diffusion for the rest.
            GrayImage remaining_mask(w, h);
            for (size_t i = 0; i < hole.size(); ++i) {
                remaining_mask.pixels[i] = hole[i] ? 255 : 0;
            }
            out = InpaintDiffusion(out, remaining_mask, 300);
            break;
        }
        // Copy donor pixels for hole positions within the window.
        for (int dy = -r; dy <= r; ++dy) {
            for (int dx = -r; dx <= r; ++dx) {
                const int tx = best_x + dx, ty = best_y + dy;
                if (tx < 0 || ty < 0 || tx >= w || ty >= h || !is_hole(tx, ty)) {
                    continue;
                }
                const uint8_t* spx = out.Pixel(donor_x + dx, donor_y + dy);
                uint8_t* dpx = out.Pixel(tx, ty);
                dpx[0] = spx[0];
                dpx[1] = spx[1];
                dpx[2] = spx[2];
                dpx[3] = 255;
                hole[static_cast<size_t>(ty) * w + tx] = 0;
                --remaining;
            }
        }
    }
    return out;
}

RgbaImage ApplyAlphaMatte(const RgbaImage& src, const GrayImage& matte) {
    if (!src.Valid() || !matte.Valid() || src.width != matte.width || src.height != matte.height)
        return {};
    RgbaImage result = src;
    const size_t count = ImageArea(src.width, src.height);
    for (size_t i = 0; i < count; ++i) {
        auto& alpha = result.pixels[i * 4 + 3];
        alpha = static_cast<uint8_t>((alpha * matte.pixels[i] + 127) / 255);
    }
    return result;
}

void AlphaBlendOver(RgbaImage& base, const RgbaImage& layer, int x, int y) {
    if (!base.Valid() || !layer.Valid()) return;
    // Compute the intersection in wider coordinates, even for INT_MIN offsets.
    const int64_t left = std::max<int64_t>(0, x), top = std::max<int64_t>(0, y);
    const int64_t right = std::min<int64_t>(base.width, int64_t(x) + layer.width);
    const int64_t bottom = std::min<int64_t>(base.height, int64_t(y) + layer.height);
    if (left >= right || top >= bottom) return;
    if (&base == &layer && (x || y)) {
        AlphaBlendOver(base, RgbaImage(layer), x, y);
        return;
    }
    for (int by = static_cast<int>(top); by < bottom; ++by) {
        for (int bx = static_cast<int>(left); bx < right; ++bx) {
            const auto* src = layer.Pixel(bx - x, by - y);
            auto* dst = base.Pixel(bx, by);
            if (!src[3]) continue;
            // Porter-Duff source-over in straight alpha. Keep the denominator
            // unrounded until after RGB normalization to avoid dark fringes.
            const int foreground = src[3] * 255;
            const int background = dst[3] * (255 - src[3]);
            const int weight = foreground + background;
            for (int c = 0; c < 3; ++c) {
                const int color = src[c] * foreground + dst[c] * background;
                dst[c] = static_cast<uint8_t>((color + weight / 2) / weight);
            }
            dst[3] = static_cast<uint8_t>((weight + 127) / 255);
        }
    }
}

}  // namespace XER::MVE
