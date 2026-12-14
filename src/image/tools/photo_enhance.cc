#include "photo_enhance.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace image::tools {

namespace {

inline uint8_t Clamp8(int v) { return static_cast<uint8_t>(std::clamp(v, 0, 255)); }

inline int Luminance(const uint8_t* px) {
    return (px[0] * 77 + px[1] * 150 + px[2] * 29) >> 8;
}

void BuildLumHistogram(const Rgb8Image& img, int hist[256]) {
    std::memset(hist, 0, 256 * sizeof(int));
    const size_t count = static_cast<size_t>(img.width) * img.height;
    for (size_t i = 0; i < count; ++i) {
        hist[Luminance(&img.pixels[i * img.channels])]++;
    }
}

int PercentileBin(const int hist[256], size_t target) {
    size_t acc = 0;
    const size_t need = std::max<size_t>(target, 1);
    for (int i = 0; i < 256; ++i) {
        acc += hist[i];
        if (acc >= need) return i;
    }
    return 255;
}

}  // namespace

bool AutoLevels(Rgb8Image& img, float clip, bool per_channel) {
    if (!img.Valid()) return false;
    const size_t count = static_cast<size_t>(img.width) * img.height;
    const size_t lo_target = static_cast<size_t>(count * clip);
    const size_t hi_target = count - lo_target;

    float scale[3], offset[3];
    if (per_channel) {
        for (int c = 0; c < 3; ++c) {
            int hist[256] = {};
            for (size_t i = 0; i < count; ++i) hist[img.pixels[i * img.channels + c]]++;
            const int lo = PercentileBin(hist, lo_target);
            const int hi = PercentileBin(hist, hi_target);
            if (hi - lo < 16) return false;
            scale[c] = 255.0f / (hi - lo);
            offset[c] = static_cast<float>(lo);
        }
    } else {
        int hist[256];
        BuildLumHistogram(img, hist);
        const int lo = PercentileBin(hist, lo_target);
        const int hi = PercentileBin(hist, hi_target);
        if (hi - lo < 16) return false;
        for (int c = 0; c < 3; ++c) {
            scale[c] = 255.0f / (hi - lo);
            offset[c] = static_cast<float>(lo);
        }
    }
    for (size_t i = 0; i < count; ++i) {
        uint8_t* px = &img.pixels[i * img.channels];
        for (int c = 0; c < 3; ++c) {
            px[c] = Clamp8(static_cast<int>(std::lround((px[c] - offset[c]) * scale[c])));
        }
    }
    return true;
}

bool AutoWhiteBalance(Rgb8Image& img, WbMode mode) {
    if (!img.Valid()) return false;
    const size_t count = static_cast<size_t>(img.width) * img.height;
    double sum[3] = {0, 0, 0};
    double est[3];

    if (mode == WbMode::kWhitePatch) {
        // Brightest-percentile pixels define the illuminant.
        int hist[256];
        BuildLumHistogram(img, hist);
        const int thresh = PercentileBin(hist, static_cast<size_t>(count * 0.99));
        size_t n = 0;
        for (size_t i = 0; i < count; ++i) {
            const uint8_t* px = &img.pixels[i * img.channels];
            if (Luminance(px) >= thresh) {
                for (int c = 0; c < 3; ++c) sum[c] += px[c];
                ++n;
            }
        }
        if (n == 0) return false;
        for (int c = 0; c < 3; ++c) est[c] = sum[c] / n;
    } else {
        // Gray world (p=1) or shades of gray (p=6, Minkowski norm).
        const double p = mode == WbMode::kShadesOfGray ? 6.0 : 1.0;
        const double inv = 255.0;
        for (size_t i = 0; i < count; ++i) {
            const uint8_t* px = &img.pixels[i * img.channels];
            for (int c = 0; c < 3; ++c) sum[c] += std::pow(px[c] / inv, p);
        }
        for (int c = 0; c < 3; ++c) est[c] = std::pow(sum[c] / count, 1.0 / p) * inv;
    }
    const double gray = (est[0] + est[1] + est[2]) / 3.0;
    if (gray < 1.0) return false;
    float gain[3];
    for (int c = 0; c < 3; ++c) {
        gain[c] = static_cast<float>(est[c] > 1.0 ? gray / est[c] : 1.0);
        // Cap the correction: extreme gains amplify noise in starved channels.
        gain[c] = std::clamp(gain[c], 0.5f, 2.5f);
    }
    for (size_t i = 0; i < count; ++i) {
        uint8_t* px = &img.pixels[i * img.channels];
        for (int c = 0; c < 3; ++c) {
            px[c] = Clamp8(static_cast<int>(std::lround(px[c] * gain[c])));
        }
    }
    return true;
}

bool BilateralFilter(Rgb8Image& img, const BilateralOptions& options) {
    if (!img.Valid()) return false;
    const int w = img.width, h = img.height, ch = img.channels;
    const float ss = options.sigma_space > 0 ? options.sigma_space : 1.0f;
    const float sc = options.sigma_color > 0 ? options.sigma_color : 1.0f;
    const int r = options.radius > 0 ? options.radius : static_cast<int>(std::ceil(ss * 2));
    const float inv_ss2 = 1.0f / (2 * ss * ss);
    const float inv_sc2 = 1.0f / (2 * sc * sc);

    // Spatial weights depend only on geometry — precompute the kernel once.
    const int kw = 2 * r + 1;
    std::vector<float> kernel(kw * kw);
    for (int dy = -r; dy <= r; ++dy) {
        for (int dx = -r; dx <= r; ++dx) {
            kernel[(dy + r) * kw + dx + r] = std::exp(-(dx * dx + dy * dy) * inv_ss2);
        }
    }

    std::vector<uint8_t> out(img.pixels.size());
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const uint8_t* center = &img.pixels[(static_cast<size_t>(y) * w + x) * ch];
            float acc[3] = {0, 0, 0};
            float wsum = 0;
            for (int dy = -r; dy <= r; ++dy) {
                const int yy = std::clamp(y + dy, 0, h - 1);
                for (int dx = -r; dx <= r; ++dx) {
                    const int xx = std::clamp(x + dx, 0, w - 1);
                    const uint8_t* nb = &img.pixels[(static_cast<size_t>(yy) * w + xx) * ch];
                    const int dr = nb[0] - center[0];
                    const int dg = nb[1] - center[1];
                    const int db = nb[2] - center[2];
                    const float range = std::exp(-(dr * dr + dg * dg + db * db) * inv_sc2);
                    const float weight = kernel[(dy + r) * kw + dx + r] * range;
                    acc[0] += nb[0] * weight;
                    acc[1] += nb[1] * weight;
                    acc[2] += nb[2] * weight;
                    wsum += weight;
                }
            }
            uint8_t* dst = &out[(static_cast<size_t>(y) * w + x) * ch];
            const float inv_w = wsum > 0 ? 1.0f / wsum : 0.0f;
            for (int c = 0; c < 3; ++c) {
                dst[c] = Clamp8(static_cast<int>(std::lround(acc[c] * inv_w)));
            }
            if (ch == 4) dst[3] = center[3];
        }
    }
    img.pixels = std::move(out);
    return true;
}

bool Clahe(Rgb8Image& img, const ClaheOptions& options) {
    if (!img.Valid()) return false;
    const int w = img.width, h = img.height, ch = img.channels;
    const int tiles = std::max(1, options.tile);
    const int tw = std::max(1, w / tiles), th = std::max(1, h / tiles);
    const int nx = (w + tw - 1) / tw, ny = (h + th - 1) / th;

    // Per-tile equalization LUTs on luminance.
    std::vector<std::vector<uint8_t>> luts(nx * ny, std::vector<uint8_t>(256));
    for (int ty = 0; ty < ny; ++ty) {
        for (int tx = 0; tx < nx; ++tx) {
            int hist[256] = {};
            const int x0 = tx * tw, y0 = ty * th;
            const int x1 = std::min(x0 + tw, w), y1 = std::min(y0 + th, h);
            const int count = (x1 - x0) * (y1 - y0);
            for (int y = y0; y < y1; ++y) {
                for (int x = x0; x < x1; ++x) {
                    hist[Luminance(&img.pixels[(static_cast<size_t>(y) * w + x) * ch])]++;
                }
            }
            // Clip and redistribute the excess uniformly.
            const int clip_count = static_cast<int>(count * options.clip_limit / 256.0f + 0.5f);
            int excess = 0;
            for (int i = 0; i < 256; ++i) {
                if (hist[i] > clip_count) {
                    excess += hist[i] - clip_count;
                    hist[i] = clip_count;
                }
            }
            const int spread = excess / 256;
            for (int i = 0; i < 256; ++i) hist[i] += spread;
            // CDF -> LUT.
            int total = 0;
            for (int i = 0; i < 256; ++i) total += hist[i];
            int acc = 0;
            auto& lut = luts[ty * nx + tx];
            const float scale = total > 0 ? 255.0f / total : 0.0f;
            for (int i = 0; i < 256; ++i) {
                acc += hist[i];
                lut[i] = Clamp8(static_cast<int>(std::lround(acc * scale)));
            }
        }
    }

    // Bilinear blend of tile LUTs, applied as a luminance ratio on RGB.
    std::vector<uint8_t> out(img.pixels.size());
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const uint8_t* px = &img.pixels[(static_cast<size_t>(y) * w + x) * ch];
            const int lum = Luminance(px);
            const float fx = std::clamp((x - tw / 2.0f) / tw, 0.0f, nx - 1.001f);
            const float fy = std::clamp((y - th / 2.0f) / th, 0.0f, ny - 1.001f);
            const int x0 = static_cast<int>(fx), y0 = static_cast<int>(fy);
            const int x1 = std::min(x0 + 1, nx - 1), y1 = std::min(y0 + 1, ny - 1);
            const float ax = fx - x0, ay = fy - y0;
            const float v00 = luts[y0 * nx + x0][lum];
            const float v10 = luts[y0 * nx + x1][lum];
            const float v01 = luts[y1 * nx + x0][lum];
            const float v11 = luts[y1 * nx + x1][lum];
            const float target = (v00 * (1 - ax) + v10 * ax) * (1 - ay) + (v01 * (1 - ax) + v11 * ax) * ay;
            uint8_t* dst = &out[(static_cast<size_t>(y) * w + x) * ch];
            if (lum > 0) {
                const float ratio = target / lum;
                for (int c = 0; c < 3; ++c) {
                    dst[c] = Clamp8(static_cast<int>(std::lround(px[c] * ratio)));
                }
            } else {
                dst[0] = dst[1] = dst[2] = static_cast<uint8_t>(std::clamp<int>(static_cast<int>(target), 0, 255));
            }
            if (ch == 4) dst[3] = px[3];
        }
    }
    img.pixels = std::move(out);
    return true;
}

bool ResizeLanczos(const Rgb8Image& src, Rgb8Image& dst, int out_w, int out_h) {
    if (!src.Valid() || out_w <= 0 || out_h <= 0) return false;
    const int w = src.width, h = src.height, ch = src.channels;
    constexpr int a = 3;
    auto lanczos = [](float x) -> float {
        if (x == 0.0f) return 1.0f;
        if (std::fabs(x) >= a) return 0.0f;
        const float px = 3.14159265358979f * x;
        return a * std::sin(px) * std::sin(px / a) / (px * px);
    };

    dst.width = out_w;
    dst.height = out_h;
    dst.channels = ch;
    dst.pixels.assign(static_cast<size_t>(out_w) * out_h * ch, 0);

    // Separable: horizontal pass into a float temp, then vertical.
    std::vector<float> tmp(static_cast<size_t>(w) * out_h * ch);
    const float sx = static_cast<float>(w) / out_w;
    const float sy = static_cast<float>(h) / out_h;
    // Minification widens the kernel so all contributing samples are counted.
    const float scale_x = std::max(sx, 1.0f);
    const float scale_y = std::max(sy, 1.0f);

    for (int oy = 0; oy < out_h; ++oy) {
        const float cy = (oy + 0.5f) * sy - 0.5f;
        const int y0 = static_cast<int>(std::ceil(cy - a * scale_y));
        const int y1 = static_cast<int>(std::floor(cy + a * scale_y));
        for (int ix = 0; ix < w; ++ix) {
            float acc[4] = {0, 0, 0, 0};
            float wsum = 0;
            for (int iy = y0; iy <= y1; ++iy) {
                const int yy = std::clamp(iy, 0, h - 1);
                const float weight = lanczos((cy - iy) / scale_y);
                const uint8_t* px = &src.pixels[(static_cast<size_t>(yy) * w + ix) * ch];
                for (int c = 0; c < ch && c < 4; ++c) acc[c] += px[c] * weight;
                wsum += weight;
            }
            float* dstp = &tmp[(static_cast<size_t>(oy) * w + ix) * ch];
            const float inv = wsum != 0 ? 1.0f / wsum : 0.0f;
            for (int c = 0; c < ch && c < 4; ++c) dstp[c] = acc[c] * inv;
        }
    }
    for (int oy = 0; oy < out_h; ++oy) {
        for (int ox = 0; ox < out_w; ++ox) {
            const float cx = (ox + 0.5f) * sx - 0.5f;
            const int x0 = static_cast<int>(std::ceil(cx - a * scale_x));
            const int x1 = static_cast<int>(std::floor(cx + a * scale_x));
            float acc[4] = {0, 0, 0, 0};
            float wsum = 0;
            for (int ix = x0; ix <= x1; ++ix) {
                const int xx = std::clamp(ix, 0, w - 1);
                const float weight = lanczos((cx - ix) / scale_x);
                const float* px = &tmp[(static_cast<size_t>(oy) * w + xx) * ch];
                for (int c = 0; c < ch && c < 4; ++c) acc[c] += px[c] * weight;
                wsum += weight;
            }
            uint8_t* dstp = &dst.pixels[(static_cast<size_t>(oy) * out_w + ox) * ch];
            const float inv = wsum != 0 ? 1.0f / wsum : 0.0f;
            for (int c = 0; c < ch; ++c) {
                const int c4 = c < 4 ? c : 3;
                dstp[c] = Clamp8(static_cast<int>(std::lround(acc[c4] * inv)));
            }
        }
    }
    return true;
}

namespace {

// sRGB gamma encode one linear channel sample.
inline uint8_t EncodeSrgb(float v) {
    v = std::clamp(v, 0.0f, 1.0f);
    const float s = v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f;
    return Clamp8(static_cast<int>(std::lround(s * 255.0f)));
}

bool ToneMap(const float* rgb_linear, int width, int height, Rgb8Image& out,
             float (*compress)(float)) {
    if (!rgb_linear || width <= 0 || height <= 0) return false;
    out.width = width;
    out.height = height;
    out.channels = 3;
    out.pixels.assign(static_cast<size_t>(width) * height * 3, 0);
    const size_t count = static_cast<size_t>(width) * height;
    for (size_t i = 0; i < count; ++i) {
        for (int c = 0; c < 3; ++c) {
            out.pixels[i * 3 + c] = EncodeSrgb(compress(rgb_linear[i * 3 + c]));
        }
    }
    return true;
}

float ReinhardCurve(float x) { return x / (1.0f + x); }

// ACES fitted approximation (Stephen Hill / Krzysztof Narkowicz).
float AcesCurve(float x) {
    constexpr float a = 2.51f, b = 0.03f, c = 2.43f, d = 0.59f, e = 0.14f;
    return std::clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0f, 1.0f);
}

}  // namespace

bool ToneMapReinhard(const float* rgb_linear, int width, int height, Rgb8Image& out) {
    return ToneMap(rgb_linear, width, height, out, ReinhardCurve);
}

bool ToneMapAces(const float* rgb_linear, int width, int height, Rgb8Image& out) {
    // ACES expects exposure-scaled input; 0.6 is the reference exposure factor.
    std::vector<float> scaled(static_cast<size_t>(width) * height * 3);
    const size_t count = static_cast<size_t>(width) * height * 3;
    for (size_t i = 0; i < count; ++i) scaled[i] = rgb_linear[i] / 0.6f;
    return ToneMap(scaled.data(), width, height, out, AcesCurve);
}

}  // namespace image::tools
