#pragma once

// Homography estimation and perspective warping for MVE.

#include "mve_contour.h"
#include "mve_image.h"

#include <array>

namespace XER::MVE {

struct Matrix3x3 {
    // Row-major 3x3.
    std::array<double, 9> m{};

    double At(int r, int c) const { return m[static_cast<size_t>(r) * 3 + c]; }
    double& At(int r, int c) { return m[static_cast<size_t>(r) * 3 + c]; }

    // Project a point; returns false when the homogeneous w is ~0.
    bool Project(float x, float y, float& out_x, float& out_y) const;
};

// Direct linear transform from exactly 4 point correspondences.
// src/dst are ordered consistently (e.g. tl, tr, br, bl). Returns false when
// the system is degenerate.
bool HomographyFrom4Points(const Point2f src[4], const Point2f dst[4], Matrix3x3& out);

// Order four corners as top-left, top-right, bottom-right, bottom-left using
// the sum/difference heuristic (smallest sum = tl, largest sum = br,
// smallest difference = tr, largest difference = bl).
void OrderCornersTLTRBRBL(Point2f corners[4]);

// Warp a grayscale image through the inverse homography into a rectangle of
// (dst_w x dst_h). Bilinear sampling; out-of-range pixels are zero.
GrayImage WarpPerspective(const GrayImage& src, const Matrix3x3& inv_h, int dst_w, int dst_h);
RgbaImage WarpPerspective(const RgbaImage& src, const Matrix3x3& inv_h, int dst_w, int dst_h);

// Convenience: invert a homography. Returns false when singular.
bool InvertHomography(const Matrix3x3& h, Matrix3x3& out);

}  // namespace XER::MVE
