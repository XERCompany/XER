#pragma once

// Shared neural-network tensor ops for the sd_base diffusion stack (CHW
// flat float blobs). Extracted from verbatim copies in sd_unet.cc and
// sd_vae_net.cc — single implementation, inline linkage.

#include <algorithm>
#include <cmath>
#include <climits>
#include <vector>

#include "content/ai/sd_base/weights/sd_safetensors.h"

namespace XER::AI::SDBase {

using Blob = std::vector<float>;  // CHW flat: [C, H, W]

namespace nn {

inline void GroupNorm(Blob& x, int c, int h, int w,
               const SdWeightTensor* gamma, const SdWeightTensor* beta,
               int groups = 32) {
    if (groups <= 0 || c <= 0 || h <= 0 || w <= 0 || h > INT_MAX / w ||
        static_cast<size_t>(c) > x.size() / h / w) return;
    groups = std::min(groups, c);
    if (c % groups != 0) return;
    const int cg = c / groups;
    const int hw = h * w;
    const float eps = 1e-5f;

    for (int g = 0; g < groups; ++g) {
        const int c0 = g * cg;
        const size_t count = static_cast<size_t>(cg) * hw;
        double sum = 0.0;
        for (int cc = 0; cc < cg; ++cc) {
            const float* p = x.data() + static_cast<size_t>(c0 + cc) * hw;
            for (int i = 0; i < hw; ++i) sum += p[i];
        }
        const double mean = sum / static_cast<double>(count);
        double var = 0.0;
        for (int cc = 0; cc < cg; ++cc) {
            const float* p = x.data() + static_cast<size_t>(c0 + cc) * hw;
            for (int i = 0; i < hw; ++i) {
                const double d = p[i] - mean;
                var += d * d;
            }
        }
        const float inv = static_cast<float>(
            1.0 / std::sqrt(var / static_cast<double>(count) + eps));
        for (int cc = 0; cc < cg; ++cc) {
            const int ch = c0 + cc;
            float* p = x.data() + static_cast<size_t>(ch) * hw;
            const float gm = gamma && ch < static_cast<int>(gamma->data.size())
                                 ? gamma->data[ch] : 1.0f;
            const float bt = beta && ch < static_cast<int>(beta->data.size())
                                 ? beta->data[ch] : 0.0f;
            for (int i = 0; i < hw; ++i) {
                p[i] = (p[i] - static_cast<float>(mean)) * inv * gm + bt;
            }
        }
    }
}

inline Blob LinearSpatial(const Blob& x, int c, int h, int w,
                   const SdWeightTensor* wt, const SdWeightTensor* bias) {
    if (!wt || wt->shape.empty() || wt->shape[0] <= 0 || wt->shape[0] > INT_MAX ||
        c <= 0 || h <= 0 || w <= 0 || h > INT_MAX / w ||
        static_cast<size_t>(c) > x.size() / h / w) return {};
    const int o = static_cast<int>(wt->shape[0]);
    if (static_cast<size_t>(o) > wt->data.size() / c ||
        (bias && bias->data.size() < static_cast<size_t>(o)) ||
        static_cast<size_t>(o) > x.max_size() / h / w) return {};
    const int hw = h * w;
    Blob y(static_cast<size_t>(o) * hw, 0.0f);
    const float* Wm = wt->data.data();
    const float* bp = bias ? bias->data.data() : nullptr;

#ifdef _OPENMP
#pragma omp parallel for schedule(static)
#endif
    for (int pos = 0; pos < hw; ++pos) {
        for (int oc = 0; oc < o; ++oc) {
            const float* wr = Wm + static_cast<size_t>(oc) * c;
            float acc = bp ? bp[oc] : 0.0f;
            for (int ic = 0; ic < c; ++ic) {
                acc += wr[ic] * x[static_cast<size_t>(ic) * hw + pos];
            }
            y[static_cast<size_t>(oc) * hw + pos] = acc;
        }
    }
    return y;
}

inline Blob CatChannels(const Blob& a, const Blob& b, int h, int w) {
    if (h <= 0 || w <= 0 || static_cast<size_t>(h) > a.max_size() / w ||
        a.size() > a.max_size() - b.size()) return {};
    const size_t plane = static_cast<size_t>(h) * w;
    if (a.size() % plane || b.size() % plane) return {};
    Blob out;
    out.reserve(a.size() + b.size());
    out.insert(out.end(), a.begin(), a.end());
    out.insert(out.end(), b.begin(), b.end());
    return out;
}

inline Blob Upsample2x(const Blob& x, int c, int h, int w) {
    if (c <= 0 || h <= 0 || w <= 0 || h > INT_MAX / 2 || w > INT_MAX / 2 ||
        static_cast<size_t>(c) > x.size() / h / w ||
        static_cast<size_t>(c) > x.max_size() / 4 / h / w) return {};
    const int nh = h * 2, nw = w * 2;
    Blob out(static_cast<size_t>(c) * nh * nw);
    for (int ch = 0; ch < c; ++ch) {
        const float* src = x.data() + static_cast<size_t>(ch) * h * w;
        float* dst = out.data() + static_cast<size_t>(ch) * nh * nw;
        for (int y = 0; y < nh; ++y) {
            const int sy = y / 2;
            for (int xx = 0; xx < nw; ++xx) {
                dst[static_cast<size_t>(y) * nw + xx] = src[static_cast<size_t>(sy) * w + (xx / 2)];
            }
        }
    }
    return out;
}

}  // namespace nn
}  // namespace XER::AI::SDBase
