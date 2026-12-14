#pragma once
#include "../core/image_buffer.h"

namespace image {

class TransformTool {
public:
    /// Bilinear resize.
    static ImageBuffer Resize(const ImageBuffer& img, int new_w, int new_h);

    /// Nearest-neighbour resize (fast).
    static ImageBuffer ResizeNN(const ImageBuffer& img, int new_w, int new_h);

    /// Scale preserving aspect ratio to fit within max_w×max_h.
    static ImageBuffer FitInto(const ImageBuffer& img, int max_w, int max_h);

    /// Affine 2D transform (3×2 matrix [a,b,c; d,e,f]).
    static ImageBuffer Affine(const ImageBuffer& img,
                               float a, float b, float c,
                               float d, float e, float f,
                               int out_w, int out_h);

    /// Lossless rotations (exact pixel remapping, no resampling).
    static ImageBuffer Rotate90(const ImageBuffer& img);
    static ImageBuffer Rotate180(const ImageBuffer& img);
    static ImageBuffer Rotate270(const ImageBuffer& img);

    /// Lossless mirror.
    static ImageBuffer FlipHorizontal(const ImageBuffer& img);

    /// Straighten a tilted photo: rotate by `degrees` (positive = clockwise)
    /// with bilinear sampling, then crop the largest inscribed axis-aligned
    /// rectangle so no empty corners remain. The classic horizon-fix op.
    static ImageBuffer Straighten(const ImageBuffer& img, float degrees);

    /// Crop to rectangle; coordinates are clamped into bounds.
    static ImageBuffer Crop(const ImageBuffer& img, int x, int y, int w, int h);
};

}  // namespace image
