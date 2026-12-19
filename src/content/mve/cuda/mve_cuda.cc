#include "config.h"
// Runtime dispatch for MVE CUDA kernels. cudart is probed dynamically so the
// library loads on machines without a driver; every entry point reports
// false there and callers run their CPU path instead. When the kernels were
// not compiled (no CUDA language), everything falls back as well.

#include "mve_cuda.h"

#include <cstring>

#if XER_PLATFORM_WINDOWS
#include <windows.h>
#endif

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

namespace {

bool ProbeCuda() {
#if defined(XER_MVE_HAS_CUDA_KERNELS)
#if XER_PLATFORM_WINDOWS
    // Presence of the runtime DLL is the cheapest first gate; device
    // enumeration happens through the runtime when kernels actually run.
    if (LoadLibraryExW(L"cudart64_13.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32 | LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR) != nullptr) {
        return true;
    }
    if (LoadLibraryExW(L"cudart64_12.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32 | LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR) != nullptr) {
        return true;
    }
    if (LoadLibraryExW(L"cudart64_110.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32 | LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR) != nullptr) {
        return true;
    }
    return false;
#else
    return true;  // linked cudart implies presence on posix builds
#endif
#else
    return false;
#endif
}

}  // namespace

bool Available() {
    static const bool available = ProbeCuda();
    return available;
}

#if defined(XER_MVE_HAS_CUDA_KERNELS)

namespace {

// Small RAII helpers around cudaMalloc/cudaMemcpy. They use the runtime API
// directly — when kernels are compiled in, cudart is linked and these
// symbols resolve.
struct DeviceBuffer {
    void* ptr = nullptr;
    size_t bytes = 0;
    bool Alloc(size_t n) {
        bytes = n;
        return cudaMalloc(&ptr, n) == cudaSuccess;
    }
    bool Upload(const void* host) {
        return cudaMemcpy(ptr, host, bytes, cudaMemcpyHostToDevice) == cudaSuccess;
    }
    bool Download(void* host) const {
        return cudaMemcpy(host, ptr, bytes, cudaMemcpyDeviceToHost) == cudaSuccess;
    }
    ~DeviceBuffer() {
        if (ptr) cudaFree(ptr);
    }
};

}  // namespace

bool ResizeRgbaBilinear(const uint8_t* src, int sw, int sh, uint8_t* dst, int dw, int dh) {
    if (!Available()) return false;
    DeviceBuffer s, d;
    if (!s.Alloc(static_cast<size_t>(sw) * sh * 4) || !d.Alloc(static_cast<size_t>(dw) * dh * 4)) return false;
    if (!s.Upload(src)) return false;
    LaunchResizeRgbaBilinear(static_cast<const uint8_t*>(s.ptr), sw, sh, static_cast<uint8_t*>(d.ptr), dw, dh, nullptr);
    if (cudaDeviceSynchronize() != cudaSuccess) return false;
    return d.Download(dst);
}

bool WarpRgba(const uint8_t* src, int sw, int sh, uint8_t* dst, int dw, int dh, const double inv_h[8]) {
    if (!Available()) return false;
    DeviceBuffer s, d;
    if (!s.Alloc(static_cast<size_t>(sw) * sh * 4) || !d.Alloc(static_cast<size_t>(dw) * dh * 4)) return false;
    if (!s.Upload(src)) return false;
    LaunchWarpRgba(static_cast<const uint8_t*>(s.ptr), sw, sh, static_cast<uint8_t*>(d.ptr), dw, dh, inv_h, nullptr);
    if (cudaDeviceSynchronize() != cudaSuccess) return false;
    return d.Download(dst);
}

bool DiffusionStep(uint8_t* rgba, const uint8_t* hole_mask, int w, int h, uint8_t* out) {
    if (!Available()) return false;
    DeviceBuffer a, m, o;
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
    DeviceBuffer a, b, m;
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
    DeviceBuffer s, d, k;
    if (!s.Alloc(px * sizeof(float)) || !d.Alloc(px * sizeof(float)) || !k.Alloc(sizeof(float) * (2 * radius + 1))) return false;
    if (!s.Upload(src) || !k.Upload(kernel)) return false;
    LaunchConvolvePass(static_cast<const float*>(s.ptr), static_cast<float*>(d.ptr), w, h,
                       static_cast<const float*>(k.ptr), radius, horizontal ? 1 : 0, nullptr);
    if (cudaDeviceSynchronize() != cudaSuccess) return false;
    return d.Download(dst);
}

#else

bool ResizeRgbaBilinear(const uint8_t*, int, int, uint8_t*, int, int) { return false; }
bool WarpRgba(const uint8_t*, int, int, uint8_t*, int, int, const double*) { return false; }
bool DiffusionStep(uint8_t*, const uint8_t*, int, int, uint8_t*) { return false; }
bool ConvolvePass(const float*, float*, int, int, const float*, int, bool) { return false; }
bool DiffusionInpaint(uint8_t*, const uint8_t*, int, int, int) { return false; }

#endif

}  // namespace XER::MVE::Cuda
