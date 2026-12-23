#pragma once

// CUDA acceleration for MVE heavy math. Runtime dispatch: when cudart is
// loadable and a device exists, operations run on the GPU; otherwise the
// caller falls back to the CPU implementation. Kernels live in
// mve_kernels.cu (compiled only when ENABLE_CUDA + CUDA language active).

#include <cstddef>
#include <cstdint>

namespace XER::MVE::Cuda {

// True when the CUDA runtime is present and at least one device is usable.
// Cached after the first call.
bool Available();

// Release retained scratch buffers on the calling worker before it goes idle.
void ReleaseWorkspace();

// Opaque per-operation implementations. All pointers host memory.
// Return false when the GPU path is unavailable/failed — caller falls back.

// RGBA bilinear resize.
bool ResizeRgbaBilinear(const uint8_t* src, int sw, int sh, uint8_t* dst, int dw, int dh);

// Perspective warp of an RGBA image: 8 coefficients of the inverse
// homography map dst pixels back into src.
bool WarpRgba(const uint8_t* src, int sw, int sh, uint8_t* dst, int dw, int dh,
              const double inv_h[8]);

// One Jacobi diffusion iteration for inpainting: pixels flagged in `hole`
// become the average of their 4-neighbors. Returns false on unavailability.
bool DiffusionStep(uint8_t* rgba, const uint8_t* hole_mask, int w, int h, uint8_t* out);

// Full diffusion inpainting loop: uploads once, ping-pongs iteration
// buffers on the device, downloads the result. `hole` marks pixels to fill.
bool DiffusionInpaint(uint8_t* rgba, const uint8_t* hole_mask, int w, int h, int iterations);

// Separable convolution pass (horizontal or vertical) on a float plane.
bool ConvolvePass(const float* src, float* dst, int w, int h, const float* kernel, int radius, bool horizontal);

}  // namespace XER::MVE::Cuda
