#include "mve_cuda.h"

#if defined(XER_MVE_HAS_CUDA_KERNELS)
#include <cuda_runtime.h>
#endif

namespace XER::MVE::Cuda {

#if defined(XER_MVE_HAS_CUDA_KERNELS)
extern "C" {
void LaunchResizeRgbaBilinear(const uint8_t* src, int sw, int sh, uint8_t* dst, int dw, int dh, cudaStream_t stream);
void LaunchWarpRgba(const uint8_t* src, int sw, int sh, uint8_t* dst, int dw, int dh, const double inv_h[8], cudaStream_t stream);
void LaunchDiffusionStep(const uint8_t* rgba, const uint8_t* hole, int w, int h, uint8_t* out, cudaStream_t stream);
void LaunchConvolvePass(const float* src, float* dst, int w, int h, const float* kernel, int radius, int horizontal, cudaStream_t stream);
}
#endif

bool Available() {
#if defined(XER_MVE_HAS_CUDA_KERNELS)
    static const bool available = [] {
        int count = 0;
        return cudaGetDeviceCount(&count) == cudaSuccess && count > 0;
    }();
    return available;
#else
    return false;
#endif
}

#if defined(XER_MVE_HAS_CUDA_KERNELS)

namespace {

// Each operation finishes its download before returning, so a worker can
// reuse the same three allocations across kernels. Never share between
// workers or pass a device allocation to a different CUDA device.
struct DeviceBuffer {
    void* ptr = nullptr;
    size_t bytes = 0, capacity = 0;
    int device = -1;
    DeviceBuffer() = default;
    DeviceBuffer(const DeviceBuffer&) = delete;
    DeviceBuffer& operator=(const DeviceBuffer&) = delete;
    void Release() {
        if (!ptr) return;
        int current = -1;
        if (cudaGetDevice(&current) != cudaSuccess) return;
        if (device != current && cudaSetDevice(device) != cudaSuccess) return;
        cudaFree(ptr);
        ptr = nullptr;
        capacity = bytes = 0;
        if (device != current) cudaSetDevice(current);
    }
    bool Alloc(size_t n) {
        int current = -1;
        if (!n || cudaGetDevice(&current) != cudaSuccess) return false;
        if (!ptr || current != device || n > capacity) {
            Release();
            if (ptr || cudaMalloc(&ptr, n) != cudaSuccess) return false;
            capacity = n;
            device = current;
        }
        bytes = n;
        return true;
    }
    bool Upload(const void* host) {
        return cudaMemcpy(ptr, host, bytes, cudaMemcpyHostToDevice) == cudaSuccess;
    }
    bool Download(void* host) const {
        return cudaMemcpy(host, ptr, bytes, cudaMemcpyDeviceToHost) == cudaSuccess;
    }
    ~DeviceBuffer() { Release(); }
};

thread_local DeviceBuffer workspace[3];

}  // namespace

void ReleaseWorkspace() {
    for (auto& slot : workspace) slot.Release();
}

bool ResizeRgbaBilinear(const uint8_t* src, int sw, int sh, uint8_t* dst, int dw, int dh) {
    if (!Available()) return false;
    auto& [s, d, unused] = workspace;
    if (!s.Alloc(static_cast<size_t>(sw) * sh * 4) || !d.Alloc(static_cast<size_t>(dw) * dh * 4)) return false;
    if (!s.Upload(src)) return false;
    LaunchResizeRgbaBilinear(static_cast<const uint8_t*>(s.ptr), sw, sh, static_cast<uint8_t*>(d.ptr), dw, dh, nullptr);
    if (cudaDeviceSynchronize() != cudaSuccess) return false;
    return d.Download(dst);
}

bool WarpRgba(const uint8_t* src, int sw, int sh, uint8_t* dst, int dw, int dh, const double inv_h[8]) {
    if (!Available()) return false;
    auto& [s, d, unused] = workspace;
    if (!s.Alloc(static_cast<size_t>(sw) * sh * 4) || !d.Alloc(static_cast<size_t>(dw) * dh * 4)) return false;
    if (!s.Upload(src)) return false;
    LaunchWarpRgba(static_cast<const uint8_t*>(s.ptr), sw, sh, static_cast<uint8_t*>(d.ptr), dw, dh, inv_h, nullptr);
    if (cudaDeviceSynchronize() != cudaSuccess) return false;
    return d.Download(dst);
}

bool DiffusionStep(uint8_t* rgba, const uint8_t* hole_mask, int w, int h, uint8_t* out) {
    if (!Available()) return false;
    auto& [a, m, o] = workspace;
    const size_t px = static_cast<size_t>(w) * h;
    if (!a.Alloc(px * 4) || !m.Alloc(px) || !o.Alloc(px * 4)) return false;
    if (!a.Upload(rgba) || !m.Upload(hole_mask)) return false;
    LaunchDiffusionStep(static_cast<const uint8_t*>(a.ptr), static_cast<const uint8_t*>(m.ptr), w, h, static_cast<uint8_t*>(o.ptr), nullptr);
    if (cudaDeviceSynchronize() != cudaSuccess) return false;
    return o.Download(out);
}

bool DiffusionInpaint(uint8_t* rgba, const uint8_t* hole_mask, int w, int h, int iterations) {
    if (!Available()) return false;
    const size_t px = static_cast<size_t>(w) * h;
    auto& [a, b, m] = workspace;
    if (!a.Alloc(px * 4) || !b.Alloc(px * 4) || !m.Alloc(px)) return false;
    if (!a.Upload(rgba) || !m.Upload(hole_mask)) return false;
    // Ping-pong between a and b on the device — no host traffic per step.
    void* cur = a.ptr;
    void* next = b.ptr;
    for (int it = 0; it < iterations; ++it) {
        LaunchDiffusionStep(static_cast<const uint8_t*>(cur), static_cast<const uint8_t*>(m.ptr),
                            w, h, static_cast<uint8_t*>(next), nullptr);
        void* tmp = cur;
        cur = next;
        next = tmp;
    }
    if (cudaDeviceSynchronize() != cudaSuccess) return false;
    // `cur` holds the latest state; copy into rgba.
    if (cudaMemcpy(rgba, cur, px * 4, cudaMemcpyDeviceToHost) != cudaSuccess) return false;
    return true;
}

bool ConvolvePass(const float* src, float* dst, int w, int h, const float* kernel, int radius, bool horizontal) {
    if (!Available()) return false;
    const size_t px = static_cast<size_t>(w) * h;
    auto& [s, d, k] = workspace;
    if (!s.Alloc(px * sizeof(float)) || !d.Alloc(px * sizeof(float)) || !k.Alloc(sizeof(float) * (2 * radius + 1))) return false;
    if (!s.Upload(src) || !k.Upload(kernel)) return false;
    LaunchConvolvePass(static_cast<const float*>(s.ptr), static_cast<float*>(d.ptr), w, h,
                       static_cast<const float*>(k.ptr), radius, horizontal ? 1 : 0, nullptr);
    if (cudaDeviceSynchronize() != cudaSuccess) return false;
    return d.Download(dst);
}

#else

void ReleaseWorkspace() {}
bool ResizeRgbaBilinear(const uint8_t*, int, int, uint8_t*, int, int) { return false; }
bool WarpRgba(const uint8_t*, int, int, uint8_t*, int, int, const double*) { return false; }
bool DiffusionStep(uint8_t*, const uint8_t*, int, int, uint8_t*) { return false; }
bool ConvolvePass(const float*, float*, int, int, const float*, int, bool) { return false; }
bool DiffusionInpaint(uint8_t*, const uint8_t*, int, int, int) { return false; }

#endif

}  // namespace XER::MVE::Cuda
