#include "mve_template.h"

#include <algorithm>
#include <cmath>

namespace XER::MVE {

namespace {

// NCC at every position using integral images. The template mean/variance
// are fixed; window sums and squared sums come from the integrals, and the
// cross-correlation term is the only per-position loop over the template.
float NccAt(const GrayImage& src, const IntegralImage& integral, uint64_t win_sq,
            const GrayImage& tmpl, float tmpl_mean, float tmpl_inv_std, int x, int y) {
    const int tw = tmpl.width, th = tmpl.height;
    const long win_sum = static_cast<long>(integral.RectSum(x, y, x + tw, y + th));
    const float n = static_cast<float>(tw) * th;
    const float win_mean = win_sum / n;
    const float win_var = static_cast<double>(win_sq) / n - win_mean * win_mean;
    if (win_var <= 1.0f) {
        return -1.0f;  // flat window cannot correlate
    }
    // Cross-correlation minus means, normalized.
    double cross = 0.0;
    for (int ty = 0; ty < th; ++ty) {
        for (int tx = 0; tx < tw; ++tx) {
            cross += static_cast<double>(tmpl.At(tx, ty)) * src.At(x + tx, y + ty);
        }
    }
    const float numer = static_cast<float>(cross / n - static_cast<double>(tmpl_mean) * win_mean);
    const float denom = std::sqrt(win_var) / tmpl_inv_std;
    if (denom < 1e-6f) {
        return -1.0f;
    }
    return numer / denom;
}

}  // namespace

TemplateMatch MatchTemplate(const GrayImage& src, const GrayImage& tmpl) {
    TemplateMatch best;
    best.score = -2.0f;
    if (!src.Valid() || !tmpl.Valid() || tmpl.width > src.width || tmpl.height > src.height) {
        return best;
    }
    // Template mean and inverse std.
    double sum = 0.0, sq = 0.0;
    for (uint8_t v : tmpl.pixels) {
        sum += v;
        sq += static_cast<double>(v) * v;
    }
    const float n = static_cast<float>(tmpl.pixels.size());
    const float mean = static_cast<float>(sum / n);
    const float var = static_cast<float>(sq / n - static_cast<double>(mean) * mean);
    if (var < 1.0f) {
        return best;  // degenerate flat template
    }
    const float inv_std = 1.0f / std::sqrt(var);

    IntegralImage integral;
    integral.Build(src);
    // Squared-pixel integral: squares fit u64 exactly (255^2 * W*H stays
    // far below 2^64), preserving full precision for the variance term.
    const int w = src.width, h = src.height;
    std::vector<uint64_t> sq_table(static_cast<size_t>(w + 1) * (h + 1), 0);
    for (int y = 0; y < h; ++y) {
        uint64_t row = 0;
        for (int x = 0; x < w; ++x) {
            const uint64_t v = static_cast<uint64_t>(src.At(x, y)) * src.At(x, y);
            row += v;
            sq_table[static_cast<size_t>(y + 1) * (w + 1) + x + 1] =
                sq_table[static_cast<size_t>(y) * (w + 1) + x + 1] + row;
        }
    }
    auto sq_sum = [&](int x0, int y0, int x1, int y1) -> uint64_t {
        const size_t stride = static_cast<size_t>(w) + 1;
        return sq_table[static_cast<size_t>(y1) * stride + x1] -
               sq_table[static_cast<size_t>(y0) * stride + x1] -
               sq_table[static_cast<size_t>(y1) * stride + x0] +
               sq_table[static_cast<size_t>(y0) * stride + x0];
    };

    for (int y = 0; y + tmpl.height <= src.height; ++y) {
        for (int x = 0; x + tmpl.width <= src.width; ++x) {
            const float score = NccAt(src, integral, sq_sum(x, y, x + tmpl.width, y + tmpl.height), tmpl, mean, inv_std, x, y);
            if (score > best.score) {
                best.score = score;
                best.x = x;
                best.y = y;
                best.width = tmpl.width;
                best.height = tmpl.height;
            }
        }
    }
    return best;
}

std::vector<TemplateMatch> MatchTemplateMultiScale(const GrayImage& src, const GrayImage& tmpl,
                                                   float min_scale, float max_scale,
                                                   float min_score, int max_matches) {
    std::vector<TemplateMatch> matches;
    if (!src.Valid() || !tmpl.Valid()) {
        return matches;
    }
    for (float scale = min_scale; scale <= max_scale * 1.001f; scale *= 1.25f) {
        const int tw = std::max(4, static_cast<int>(tmpl.width * scale));
        const int th = std::max(4, static_cast<int>(tmpl.height * scale));
        if (tw > src.width || th > src.height) {
            continue;
        }
        const GrayImage scaled = ResizeBilinear(tmpl, tw, th);
        TemplateMatch m = MatchTemplate(src, scaled);
        if (m.score >= min_score) {
            matches.push_back(m);
        }
    }
    // NMS: sort by score, suppress overlapping matches (IoU > 0.3).
    std::sort(matches.begin(), matches.end(), [](const TemplateMatch& a, const TemplateMatch& b) {
        return a.score > b.score;
    });
    std::vector<TemplateMatch> kept;
    for (const TemplateMatch& m : matches) {
        bool suppressed = false;
        for (const TemplateMatch& k : kept) {
            const int ix0 = std::max(m.x, k.x), iy0 = std::max(m.y, k.y);
            const int ix1 = std::min(m.x + m.width, k.x + k.width);
            const int iy1 = std::min(m.y + m.height, k.y + k.height);
            if (ix1 > ix0 && iy1 > iy0) {
                const float inter = static_cast<float>((ix1 - ix0) * (iy1 - iy0));
                const float uni = static_cast<float>(m.width * m.height + k.width * k.height) - inter;
                if (inter / uni > 0.3f) {
                    suppressed = true;
                    break;
                }
            }
        }
        if (!suppressed) {
            kept.push_back(m);
            if (static_cast<int>(kept.size()) >= max_matches) {
                break;
            }
        }
    }
    return kept;
}

}  // namespace XER::MVE
