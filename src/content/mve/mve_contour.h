#pragma once

// Contour extraction and polygon approximation for MVE.

#include "mve_image.h"

#include <vector>

namespace XER::MVE {

struct Point2f {
    float x = 0.0f;
    float y = 0.0f;
};

struct Contour {
    std::vector<Point2f> points;
    bool closed = true;

    float Perimeter() const;
    double Area() const;  // signed shoelace area
};

// Suzuki-Abe border following on a binary image (non-zero = foreground).
// Returns outer contours only (retrieval mode external), which is what
// document/blob detection needs.
std::vector<Contour> FindContours(const GrayImage& binary);

// Douglas-Peucker polyline simplification. epsilon is the maximum allowed
// perpendicular deviation in pixels.
std::vector<Point2f> ApproxPolygon(const std::vector<Point2f>& poly, float epsilon, bool closed = true);

// Convex hull (Andrew monotone chain) of a point set.
std::vector<Point2f> ConvexHull(std::vector<Point2f> points);

}  // namespace XER::MVE
