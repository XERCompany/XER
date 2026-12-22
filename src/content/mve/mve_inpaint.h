#pragma once

// Inpainting for MVE object replacement/removal.
//
// Two classical methods, both hand-written:
//   - Diffusion inpainting: iterative Laplacian smoothing constrained to the
//     mask interior, seeded by inward boundary propagation. Best for small
//     holes, scratches, thin object removal.
//   - Exemplar inpainting: priority-guided patch fill (Criminisi-style
//     simplified): boundary patch with the most known pixels is matched
//     against the rest of the image and completed from the best donor.
//     Best for larger object removal where texture must continue.
//
// Replacement compositing: after removal, a replacement object RGBA layer can
// be alpha-blended at the cleared region.

#include "mve_image.h"

namespace XER::MVE {

// mask: non-zero marks pixels to fill. Returns inpainted copy.
RgbaImage InpaintDiffusion(const RgbaImage& src, const GrayImage& mask, int iterations = 200);

// patch_radius half-size of match windows (typically 4-6).
RgbaImage InpaintExemplar(const RgbaImage& src, const GrayImage& mask, int patch_radius = 5);

// Multiply straight RGBA alpha by a source-sized matte. Zero hides a pixel
// and 255 retains its original opacity. The source color channels are kept.
RgbaImage ApplyAlphaMatte(const RgbaImage& src, const GrayImage& matte);

// Composite a straight-alpha RGBA layer over a straight-alpha base at (x, y).
void AlphaBlendOver(RgbaImage& base, const RgbaImage& layer, int x, int y);

}  // namespace XER::MVE
