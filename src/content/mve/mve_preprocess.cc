#include "mve_preprocess.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <type_traits>
#include <deque>

namespace XER::MVE {

GrayImage GaussianBlur(const GrayImage& src, float sigma) {
    if (!src.Valid() || !std::isfinite(sigma) || sigma > 46340.f / 3) return {};
    if (sigma <= 0.0f || sigma * sigma == 0) {
        return src;
    }
    const int radius = std::max(1, static_cast<int>(std::ceil(sigma * 3.0f)));
    std::vector<float> kernel(2 * radius + 1);
    float ksum = 0.0f;
    for (int i = -radius; i <= radius; ++i) {
        const float v = std::exp(-0.5f * (i * i) / (sigma * sigma));
        kernel[i + radius] = v;
        ksum += v;
    }
    for (float& v : kernel) {
        v /= ksum;
    }

    // Horizontal pass into float, then vertical back to u8.
    FloatImage tmp(src.width, src.height);
    for (int y = 0; y < src.height; ++y) {
        for (int x = 0; x < src.width; ++x) {
            float acc = 0.0f;
            for (int k = -radius; k <= radius; ++k) {
                acc += kernel[k + radius] * src.AtClamped(x + k, y);
            }
            tmp.At(x, y) = acc;
        }
    }
    GrayImage out(src.width, src.height);
    for (int y = 0; y < src.height; ++y) {
        for (int x = 0; x < src.width; ++x) {
            float acc = 0.0f;
            for (int k = -radius; k <= radius; ++k) {
                const int yy = std::clamp(y + k, 0, src.height - 1);
                acc += kernel[k + radius] * tmp.At(x, yy);
            }
            out.At(x, y) = static_cast<uint8_t>(std::clamp(acc, 0.0f, 255.0f));
        }
    }
    return out;
}

void SobelGradients(const GrayImage& src, FloatImage& gx, FloatImage& gy) {
    if (!src.Valid()) {
        gx = gy = {};
        return;
    }
    gx = FloatImage(src.width, src.height);
    gy = FloatImage(src.width, src.height);
    for (int y = 0; y < src.height; ++y) {
        for (int x = 0; x < src.width; ++x) {
            const float tl = src.AtClamped(x - 1, y - 1), tc = src.AtClamped(x, y - 1), tr = src.AtClamped(x + 1, y - 1);
            const float ml = src.AtClamped(x - 1, y), mr = src.AtClamped(x + 1, y);
            const float bl = src.AtClamped(x - 1, y + 1), bc = src.AtClamped(x, y + 1), br = src.AtClamped(x + 1, y + 1);
            gx.At(x, y) = (tr + 2.0f * mr + br) - (tl + 2.0f * ml + bl);
            gy.At(x, y) = (bl + 2.0f * bc + br) - (tl + 2.0f * tc + tr);
        }
    }
}

GrayImage SobelMagnitude(const GrayImage& src) {
    if (!src.Valid()) return {};
    FloatImage gx, gy;
    SobelGradients(src, gx, gy);
    GrayImage out(src.width, src.height);
    for (size_t i = 0; i < out.pixels.size(); ++i) {
        const float mag = std::sqrt(gx.pixels[i] * gx.pixels[i] + gy.pixels[i] * gy.pixels[i]) * 0.25f;
        out.pixels[i] = static_cast<uint8_t>(std::clamp(mag, 0.0f, 255.0f));
    }
    return out;
}

GrayImage CannyEdges(const GrayImage& src, float low_thresh, float high_thresh) {
    if (!src.Valid()) return {};
    const GrayImage blurred = GaussianBlur(src, 1.4f);
    FloatImage gx, gy;
    SobelGradients(blurred, gx, gy);
    const int w = src.width;
    const int h = src.height;

    // Non-maximum suppression: quantize the gradient angle to 4 sectors and
    // compare against the two neighbors along the gradient direction.
    std::vector<float> nms(static_cast<size_t>(w) * h, 0.0f);
    auto mag_at = [&](int x, int y) -> float {
        if (x < 0 || y < 0 || x >= w || y >= h) {
            return 0.0f;
        }
        const size_t i = static_cast<size_t>(y) * w + x;
        return std::sqrt(gx.pixels[i] * gx.pixels[i] + gy.pixels[i] * gy.pixels[i]);
    };
    for (int y = 1; y < h - 1; ++y) {
        for (int x = 1; x < w - 1; ++x) {
            const size_t i = static_cast<size_t>(y) * w + x;
            const float gxv = gx.pixels[i];
            const float gyv = gy.pixels[i];
            const float mag = std::sqrt(gxv * gxv + gyv * gyv);
            float angle = std::atan2(gyv, gxv) * 57.2957795f;
            if (angle < 0.0f) {
                angle += 180.0f;
            }
            float n1 = 0.0f;
            float n2 = 0.0f;
            if (angle < 22.5f || angle >= 157.5f) {
                n1 = mag_at(x + 1, y);
                n2 = mag_at(x - 1, y);
            } else if (angle < 67.5f) {
                n1 = mag_at(x + 1, y + 1);
                n2 = mag_at(x - 1, y - 1);
            } else if (angle < 112.5f) {
                n1 = mag_at(x, y + 1);
                n2 = mag_at(x, y - 1);
            } else {
                n1 = mag_at(x - 1, y + 1);
                n2 = mag_at(x + 1, y - 1);
            }
            if (mag >= n1 && mag >= n2) {
                nms[i] = mag;
            }
        }
    }

    // Hysteresis: strong edges seed a flood fill that picks up weak edges.
    GrayImage out(w, h);
    std::deque<std::pair<int, int>> stack;
    std::vector<uint8_t> state(static_cast<size_t>(w) * h, 0);  // 0 none, 1 weak, 2 strong/accepted
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const size_t i = static_cast<size_t>(y) * w + x;
            if (nms[i] >= high_thresh) {
                state[i] = 2;
                stack.emplace_back(x, y);
                out.pixels[i] = 255;
            } else if (nms[i] >= low_thresh) {
                state[i] = 1;
            }
        }
    }
    while (!stack.empty()) {
        const auto [cx, cy] = stack.front();
        stack.pop_front();
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                const int nx = cx + dx;
                const int ny = cy + dy;
                if (nx < 0 || ny < 0 || nx >= w || ny >= h) {
                    continue;
                }
                const size_t ni = static_cast<size_t>(ny) * w + nx;
                if (state[ni] == 1) {
                    state[ni] = 2;
                    out.pixels[ni] = 255;
                    stack.emplace_back(nx, ny);
                }
            }
        }
    }
    return out;
}

int OtsuThreshold(const GrayImage& src) {
    uint64_t hist[256] = {};
    if (!src.Valid()) return 127;
    const size_t area = ImageArea(src.width, src.height);
    for (size_t i = 0; i < area; ++i) ++hist[src.pixels[i]];
    const double total = static_cast<double>(area);
    double sum_all = 0.0;
    for (int i = 0; i < 256; ++i) {
        sum_all += i * static_cast<double>(hist[i]);
    }
    double sum_bg = 0.0;
    double weight_bg = 0.0;
    double best_var = -1.0;
    int best_t = 127;
    for (int t = 0; t < 256; ++t) {
        weight_bg += hist[t];
        if (weight_bg == 0.0) {
            continue;
        }
        const double weight_fg = total - weight_bg;
        if (weight_fg == 0.0) {
            break;
        }
        sum_bg += t * static_cast<double>(hist[t]);
        const double mean_bg = sum_bg / weight_bg;
        const double mean_fg = (sum_all - sum_bg) / weight_fg;
        const double diff = mean_bg - mean_fg;
        const double var_between = weight_bg * weight_fg * diff * diff;
        if (var_between > best_var) {
            best_var = var_between;
            best_t = t;
        }
    }
    return best_t;
}

GrayImage Binarize(const GrayImage& src, int threshold) {
    if (!src.Valid()) return {};
    GrayImage out(src.width, src.height);
    for (size_t i = 0; i < src.pixels.size() && i < out.pixels.size(); ++i) {
        out.pixels[i] = src.pixels[i] >= threshold ? 255 : 0;
    }
    return out;
}

GrayImage BinarizeOtsu(const GrayImage& src) {
    // The threshold itself belongs to the dark histogram class.
    return Binarize(src, OtsuThreshold(src) + 1);
}

GrayImage AdaptiveThreshold(const GrayImage& src, int radius, float bias) {
    if (!src.Valid() || radius < 0) return {};
    radius = std::min(radius, std::max(src.width, src.height));
    IntegralImage integral;
    integral.Build(src);
    GrayImage out(src.width, src.height);
    for (int y = 0; y < src.height; ++y) {
        for (int x = 0; x < src.width; ++x) {
            const int x0 = std::max(0, x - radius), y0 = std::max(0, y - radius);
            const int x1 = x + std::min(radius, src.width - x - 1) + 1;
            const int y1 = y + std::min(radius, src.height - y - 1) + 1;
            const float area = static_cast<float>(x1 - x0) * (y1 - y0);
            const uint64_t sum = integral.RectSum(x0, y0, x1, y1);
            const float mean = static_cast<float>(sum) / area;
            out.At(x, y) = (src.At(x, y) >= mean - bias) ? 255 : 0;
        }
    }
    return out;
}

GrayImage SauvolaThreshold(const GrayImage& src, int radius, float k) {
    if (!src.Valid() || radius < 1 || !(k >= 0 && k <= 1)) return {};
    const int w = src.width, h = src.height;
    GrayImage output(w, h);
    // Sliding column sums keep temporary storage proportional to image width.
    struct Column { double sum = 0, squares = 0; };
    std::vector<Column> columns(w);
    auto update_row = [&](int y, int sign) {
        for (int x = 0; x < w; ++x) {
            const int v = src.At(x, y);
            columns[x].sum += sign * v;
            columns[x].squares += sign * v * v;
        }
    };
    for (int y = 0; y < std::min(radius, h); ++y) update_row(y, 1);
    for (int y = 0; y < h; ++y) {
        if (y > radius) update_row(y - radius - 1, -1);
        if (radius < h - y) update_row(y + radius, 1);
        const int rows = 1 + std::min(y, radius) + std::min(h - y - 1, radius);
        double sum = 0, squares = 0;
        int left = 0, right = 0;
        for (int x = 0; x < w; ++x) {
            while (right <= x + std::min(radius, w - x - 1)) {
                sum += columns[right].sum;
                squares += columns[right++].squares;
            }
            if (left < x - radius) {
                sum -= columns[left].sum;
                squares -= columns[left++].squares;
            }
            const double count = static_cast<double>(rows) * (right - left);
            const double mean = sum / count;
            const double deviation = std::sqrt(std::max(0.0, squares / count - mean * mean));
            const double threshold = mean * (1 + k * (deviation / 128 - 1));
            output.At(x, y) = src.At(x, y) > threshold ? 255 : 0;
        }
    }
    return output;
}

// Repeating a 3x3 min/max filter r times is a square of radius r.
// Scan each axis with a monotone queue. Each sample enters and leaves once.
template <bool DilatePixels>
static GrayImage MorphSquare(const GrayImage& src, int radius) {
    if (!src.Valid()) return {};
    if (radius <= 0) return src;
    const int w = src.width, h = src.height;
    GrayImage horizontal(w, h), output(w, h);
    std::vector<int> queue(std::max(w, h));
    auto scan = [&](const uint8_t* in, uint8_t* out, int length, size_t stride) {
        int head = 0, tail = 0, next = 0;
        for (int i = 0; i < length; ++i) {
            while (head < tail && queue[head] < i - radius) ++head;
            const int right = i + std::min(radius, length - 1 - i);
            for (; next <= right; ++next) {
                const auto value = in[next * stride];
                while (head < tail) {
                    const auto last = in[queue[tail - 1] * stride];
                    if (DilatePixels ? last > value : last < value) break;
                    --tail;
                }
                queue[tail++] = next;
            }
            out[i * stride] = in[queue[head] * stride];
        }
    };
    for (int y = 0; y < h; ++y) {
        const auto row = static_cast<size_t>(y) * w;
        scan(src.pixels.data() + row, horizontal.pixels.data() + row, w, 1);
    }
    for (int x = 0; x < w; ++x)
        scan(horizontal.pixels.data() + x, output.pixels.data() + x, h, w);
    return output;
}

GrayImage Dilate(const GrayImage& src, int iterations) {
    return MorphSquare<true>(src, iterations);
}

GrayImage Erode(const GrayImage& src, int iterations) {
    return MorphSquare<false>(src, iterations);
}

GrayImage MorphClose(const GrayImage& src, int iterations) {
    return Erode(Dilate(src, iterations), iterations);
}

GrayImage MorphOpen(const GrayImage& src, int iterations) {
    return Dilate(Erode(src, iterations), iterations);
}

GrayImage HybridBinarize(const GrayImage& src, int block) {
    GrayImage out(src.width, src.height);
    if (!src.Valid() || block < 1) return {};
    const int global_t = OtsuThreshold(src);
    const int bx_count = (src.width + block - 1) / block;
    const int by_count = (src.height + block - 1) / block;
    std::vector<int> thresholds(static_cast<size_t>(bx_count) * by_count, global_t);
    for (int by = 0; by < by_count; ++by) {
        for (int bx = 0; bx < bx_count; ++bx) {
            const int x0 = bx * block, y0 = by * block;
            const int x1 = std::min(x0 + block, src.width);
            const int y1 = std::min(y0 + block, src.height);
            int lo = 255, hi = 0;
            long sum = 0;
            for (int y = y0; y < y1; ++y) {
                for (int x = x0; x < x1; ++x) {
                    const int v = src.At(x, y);
                    lo = std::min(lo, v);
                    hi = std::max(hi, v);
                    sum += v;
                }
            }
            // Dynamic-range gate: uniform blocks inherit the global threshold,
            // contrast blocks split at their local mean.
            if (hi - lo >= 32) {
                thresholds[static_cast<size_t>(by) * bx_count + bx] =
                    static_cast<int>(sum / ((x1 - x0) * (y1 - y0)));
            }
        }
    }
    // Blocks are compared per-pixel against their block threshold. A small
    // guard band keeps mid-gray noise from becoming black.
    for (int y = 0; y < src.height; ++y) {
        for (int x = 0; x < src.width; ++x) {
            const int bx = std::min(x / block, bx_count - 1);
            const int by = std::min(y / block, by_count - 1);
            const int t = thresholds[static_cast<size_t>(by) * bx_count + bx];
            out.At(x, y) = src.At(x, y) <= t ? 0 : 255;
        }
    }
    return out;
}

GrayImage MedianFilter(const GrayImage& src, int radius) {
    GrayImage out(src.width, src.height);
    if (!src.Valid() || radius < 1) return src;
    const int w = src.width, h = src.height;
    std::vector<uint8_t> window;
    window.reserve((2 * radius + 1) * (2 * radius + 1));
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            window.clear();
            for (int dy = -radius; dy <= radius; ++dy) {
                const int yy = std::clamp(y + dy, 0, h - 1);
                for (int dx = -radius; dx <= radius; ++dx) {
                    const int xx = std::clamp(x + dx, 0, w - 1);
                    window.push_back(src.At(xx, yy));
                }
            }
            const size_t mid = window.size() / 2;
            std::nth_element(window.begin(), window.begin() + mid, window.end());
            out.At(x, y) = window[mid];
        }
    }
    return out;
}

namespace {

// Core division-normalize once the background estimate exists.
template <typename Img>
Img DeshadowDivide(const Img& src, const GrayImage& bg) {
    Img out = src;
    const int w = src.width, h = src.height;
    const int ch = std::is_same<Img, RgbaImage>::value ? 4 : 1;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const float b = std::max<int>(bg.At(x, y), 16);  // avoid amplifying noise in true black
            const float scale = 255.0f / b;
            if constexpr (std::is_same<Img, RgbaImage>::value) {
                uint8_t* px = &out.pixels[(static_cast<size_t>(y) * w + x) * 4];
                for (int c = 0; c < 3; ++c) {
                    px[c] = static_cast<uint8_t>(std::clamp<int>(static_cast<int>(px[c] * scale), 0, 255));
                }
            } else {
                const int v = out.At(x, y);
                out.At(x, y) = static_cast<uint8_t>(std::clamp<int>(static_cast<int>(v * scale), 0, 255));
            }
        }
    }
    (void)ch;
    return out;
}

GrayImage EstimateBackground(const GrayImage& src, int radius_text, int radius_smooth) {
    // Dilation spreads the bright paper into the dark strokes; large radius
    // relative to stroke width removes text almost entirely.
    GrayImage dilated = Dilate(src, std::max(1, radius_text / 2));
    // Median smoothing kills dilation artifacts and edges of shadows.
    return MedianFilter(dilated, radius_smooth);
}

}  // namespace

GrayImage Deshadow(const GrayImage& src, int radius_text, int radius_smooth) {
    if (!src.Valid()) return src;
    const GrayImage bg = EstimateBackground(src, radius_text, radius_smooth);
    return DeshadowDivide(src, bg);
}

RgbaImage Deshadow(const RgbaImage& src, int radius_text, int radius_smooth) {
    if (!src.Valid()) return src;
    // Background estimate comes from luminance so chroma shadows divide out too.
    GrayImage lum(src.width, src.height);
    for (size_t i = 0; i < static_cast<size_t>(src.width) * src.height; ++i) {
        lum.pixels[i] = static_cast<uint8_t>(
            (src.pixels[i * 4] * 77 + src.pixels[i * 4 + 1] * 150 + src.pixels[i * 4 + 2] * 29) >> 8);
    }
    const GrayImage bg = EstimateBackground(lum, radius_text, radius_smooth);
    return DeshadowDivide(src, bg);
}

}  // namespace XER::MVE
