#pragma once

// Document detection and rectification.
//
// Pipeline (all classical, hand-written):
//   grayscale -> downscale for speed -> gaussian blur -> Canny edges ->
//   morphological close -> outer contours -> Douglas-Peucker quadrilateral
//   approximation -> largest plausible quad -> ordered corners -> homography
//   -> birds-eye warp.
//
// For live camera use, the detected quad is exposed so the UI can draw an
// adjustable frame in a user-chosen color and snap it onto the document.

#include "mve_contour.h"
#include "mve_homography.h"
#include "mve_image.h"

#include <vector>

namespace XER::MVE {

struct DocumentQuad {
    // Ordered TL, TR, BR, BL in source image coordinates.
    Point2f corners[4];
    float confidence = 0.0f;  // heuristic score 0..1
    bool valid = false;
};

struct DocumentDetectionOptions {
    int max_analysis_dimension = 800;  // detection runs on a downscaled copy
    float min_quad_area_fraction = 0.15f;  // of the analysis image
    float approx_epsilon_fraction = 0.02f;  // of contour perimeter
    float canny_low = 40.0f;
    float canny_high = 100.0f;
};

// Find the most document-like quadrilateral in the image. Corners are in
// original-image coordinates regardless of internal downscaling.
DocumentQuad DetectDocumentQuad(const GrayImage& src, const DocumentDetectionOptions& options = {});

// Rectify a detected quad into a flat document image. Output dimensions are
// derived from the quad's own aspect (max edge lengths) unless overridden.
RgbaImage ExtractDocument(const RgbaImage& src, const DocumentQuad& quad, int out_w = 0, int out_h = 0);
GrayImage ExtractDocument(const GrayImage& src, const DocumentQuad& quad, int out_w = 0, int out_h = 0);

// Correct perspective, then optionally prepare a grayscale or local
// black-and-white scan for OCR or PDF export.
enum class DocumentMode { Color, Grayscale, Binary };
RgbaImage PrepareDocument(const RgbaImage& src, const DocumentQuad& quad,
                          DocumentMode mode = DocumentMode::Color);

// Interactive refinement: given a user-dragged frame (any convex quad) and
// the detected document edges, snap each corner to the nearest strong edge
// intersection within the snap radius. Returns the snapped quad; unchanged
// corners stay as-is when no edge is nearby.
DocumentQuad SnapQuadToEdges(const GrayImage& edges, const DocumentQuad& user_quad, float snap_radius = 24.0f);

// Draw the document quad as a colored frame over an RGBA image (camera
// preview overlay). `color` is user-selected per the MVE spec; thickness in
// pixels. Corner handles drawn as filled discs for grab affordance.
void DrawDocumentFrame(RgbaImage& image, const DocumentQuad& quad,
                       uint8_t r, uint8_t g, uint8_t b, int thickness = 2, bool corner_handles = true);

// Draw an arbitrary polyline overlay (used for tracked face boxes, detection
// boxes, OCR line boxes).
void DrawPolyline(RgbaImage& image, const float points[][2], int count, bool closed,
                  uint8_t r, uint8_t g, uint8_t b, int thickness = 1);

}  // namespace XER::MVE


