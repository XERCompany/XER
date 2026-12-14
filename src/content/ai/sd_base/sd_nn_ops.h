#pragma once

// Shared neural-network tensor ops for the sd_base diffusion stack (CHW
// flat float blobs). Extracted from verbatim copies in sd_unet.cc and
// sd_vae_net.cc — single implementation, inline linkage.

#include <algorithm>
#include <cmath>
#include <vector>

#include "content/ai/sd_base/weights/sd_safetensors.h"

namespace XER::AI::SDBase {

using Blob = std::vector<float>;  // CHW flat: [C, H, W]

namespace nn {

inline void GroupNorm(Blob& x, int c, int h, int w,
               const SdWeightTensor* gamma, const SdWeightTensor* beta,
               int groups = 32) {
    if (c <= 0 || h <= 0 || w <= 0) return;
    groups = std::min(groups, c);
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
    const int o = static_cast<int>(wt->shape[0]);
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
    const int ca = static_cast<int>(a.size() / (h * w));
    const int cb = static_cast<int>(b.size() / (h * w));
    Blob out(static_cast<size_t>(ca + cb) * h * w);
    const size_t plane = static_cast<size_t>(h) * w;
    std::memcpy(out.data(), a.data(), plane * ca * sizeof(float));
    std::memcpy(out.data() + plane * ca, b.data(), plane * cb * sizeof(float));
    return out;
}

inline Blob Upsample2x(const Blob& x, int c, int h, int w) {
    const int nh = h * 2, nw = w * 2;
    Blob out(static_cast<size_t>(c) * nh * nw);
    for (int ch = 0; ch < c; ++ch) {
        const float* src = x.data() + static_cast<size_t>(ch) * h * w;
        float* dst = out.data() + static_cast<size_t>(ch) * nh * nw;
        for (int y = 0; y < nh; ++y) {
            const int sy = y / 2;
            for (int xx = 0; xx < nw; ++xx) {
                dst[y * nw + xx] = src[sy * w + (xx / 2)];
            }
        }
    }
    return out;
}

}  // namespace nn
}  // namespace XER::AI::SDBase
