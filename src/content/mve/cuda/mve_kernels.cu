// CUDA kernels for MVE. Compiled only when ENABLE_CUDA and the CUDA
// language are active; mve_cuda.cc dispatches at runtime and falls back
// to CPU paths otherwise.

#include <cuda_runtime.h>
#include <cstdint>

namespace XER::MVE::Cuda {

__global__ void ResizeRgbaBilinearKernel(const uint8_t* src, int sw, int sh,
                                         uint8_t* dst, int dw, int dh) {
    const int x = blockIdx.x * blockDim.x + threadIdx.x;
    const int y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x >= dw || y >= dh) return;
    const float fx = (x + 0.5f) * sw / dw - 0.5f;
    const float fy = (y + 0.5f) * sh / dh - 0.5f;
    const int x0 = max(0, (int)floorf(fx));
    const int y0 = max(0, (int)floorf(fy));
    const int x1 = min(sw - 1, x0 + 1);
    const int y1 = min(sh - 1, y0 + 1);
    const float tx = fminf(fmaxf(fx - x0, 0.0f), 1.0f);
    const float ty = fminf(fmaxf(fy - y0, 0.0f), 1.0f);
    for (int c = 0; c < 4; ++c) {
        const float v00 = src[(y0 * sw + x0) * 4 + c];
        const float v10 = src[(y0 * sw + x1) * 4 + c];
        const float v01 = src[(y1 * sw + x0) * 4 + c];
        const float v11 = src[(y1 * sw + x1) * 4 + c];
        const float top = v00 + (v10 - v00) * tx;
        const float bot = v01 + (v11 - v01) * tx;
        dst[(y * dw + x) * 4 + c] = (uint8_t)fminf(fmaxf(top + (bot - top) * ty + 0.5f, 0.0f), 255.0f);
    }
}

__global__ void WarpRgbaKernel(const uint8_t* src, int sw, int sh,
                               uint8_t* dst, int dw, int dh,
                               double a, double b, double c, double d,
                               double e, double f, double g, double h) {
    const int x = blockIdx.x * blockDim.x + threadIdx.x;
    const int y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x >= dw || y >= dh) return;
    const double den = g * x + h * y + 1.0;
    const float fx = (float)((a * x + b * y + c) / den);
    const float fy = (float)((d * x + e * y + f) / den);
    uint8_t* out = dst + (y * dw + x) * 4;
    if (!(fx >= 0 && fy >= 0 && fx <= sw - 1 && fy <= sh - 1)) {
        out[0] = out[1] = out[2] = 0;
        out[3] = 0;
        return;
    }
    const int x0 = (int)fx, y0 = (int)fy;
    const int x1 = min(x0 + 1, sw - 1), y1 = min(y0 + 1, sh - 1);
    const float tx = fx - x0, ty = fy - y0;
    for (int ch = 0; ch < 4; ++ch) {
        const float v00 = src[(y0 * sw + x0) * 4 + ch];
        const float v10 = src[(y0 * sw + x1) * 4 + ch];
        const float v01 = src[(y1 * sw + x0) * 4 + ch];
        const float v11 = src[(y1 * sw + x1) * 4 + ch];
        const float top = v00 + (v10 - v00) * tx;
        const float bot = v01 + (v11 - v01) * tx;
        out[ch] = (uint8_t)fminf(fmaxf(top + (bot - top) * ty + 0.5f, 0.0f), 255.0f);
    }
}

__global__ void DiffusionStepKernel(const uint8_t* rgba, const uint8_t* hole,
                                    int w, int h, uint8_t* out) {
    const int x = blockIdx.x * blockDim.x + threadIdx.x;
    const int y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x >= w || y >= h) return;
    const int idx = y * w + x;
    if (!hole[idx]) {
        for (int c = 0; c < 4; ++c) out[idx * 4 + c] = rgba[idx * 4 + c];
        return;
    }
    int sr = 0, sg = 0, sb = 0, count = 0;
    if (x + 1 < w) { const int n = (idx + 1) * 4; sr += rgba[n]; sg += rgba[n+1]; sb += rgba[n+2]; ++count; }
    if (x > 0)     { const int n = (idx - 1) * 4; sr += rgba[n]; sg += rgba[n+1]; sb += rgba[n+2]; ++count; }
    if (y + 1 < h) { const int n = (idx + w) * 4; sr += rgba[n]; sg += rgba[n+1]; sb += rgba[n+2]; ++count; }
    if (y > 0)     { const int n = (idx - w) * 4; sr += rgba[n]; sg += rgba[n+1]; sb += rgba[n+2]; ++count; }
    if (count > 0) {
        out[idx * 4 + 0] = (uint8_t)(sr / count);
        out[idx * 4 + 1] = (uint8_t)(sg / count);
        out[idx * 4 + 2] = (uint8_t)(sb / count);
        out[idx * 4 + 3] = rgba[idx * 4 + 3];
    }
}

__global__ void ConvolvePassKernel(const float* src, float* dst, int w, int h,
                                   const float* kernel, int radius, int horizontal) {
    const int x = blockIdx.x * blockDim.x + threadIdx.x;
    const int y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x >= w || y >= h) return;
    float acc = 0.0f;
    for (int k = -radius; k <= radius; ++k) {
        int xx = horizontal ? min(w - 1, max(0, x + k)) : x;
        int yy = horizontal ? y : min(h - 1, max(0, y + k));
        acc += src[yy * w + xx] * kernel[k + radius];
    }
    dst[y * w + x] = acc;
}

extern "C" void LaunchResizeRgbaBilinear(const uint8_t* src, int sw, int sh,
                                         uint8_t* dst, int dw, int dh,
                                         cudaStream_t stream) {
    const dim3 block(16, 16);
    const dim3 grid((dw + 15) / 16, (dh + 15) / 16);
    ResizeRgbaBilinearKernel<<<grid, block, 0, stream>>>(src, sw, sh, dst, dw, dh);
}

extern "C" void LaunchWarpRgba(const uint8_t* src, int sw, int sh,
                               uint8_t* dst, int dw, int dh, const double inv_h[8],
                               cudaStream_t stream) {
    const dim3 block(16, 16);
    const dim3 grid((dw + 15) / 16, (dh + 15) / 16);
    WarpRgbaKernel<<<grid, block, 0, stream>>>(src, sw, sh, dst, dw, dh,
        inv_h[0], inv_h[1], inv_h[2], inv_h[3], inv_h[4], inv_h[5], inv_h[6], inv_h[7]);
}

extern "C" void LaunchDiffusionStep(const uint8_t* rgba, const uint8_t* hole,
                                    int w, int h, uint8_t* out, cudaStream_t stream) {
    const dim3 block(16, 16);
    const dim3 grid((w + 15) / 16, (h + 15) / 16);
    DiffusionStepKernel<<<grid, block, 0, stream>>>(rgba, hole, w, h, out);
}

extern "C" void LaunchConvolvePass(const float* src, float* dst, int w, int h,
                                   const float* kernel, int radius, int horizontal,
                                   cudaStream_t stream) {
    const dim3 block(16, 16);
    const dim3 grid((w + 15) / 16, (h + 15) / 16);
    ConvolvePassKernel<<<grid, block, 0, stream>>>(src, dst, w, h, kernel, radius, horizontal);
}

}  // namespace XER::MVE::Cuda
