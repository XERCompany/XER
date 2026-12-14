#include "mve_document.h"

#include "mve_preprocess.h"

#include <algorithm>
#include <cmath>

namespace XER::MVE {

static float QuadArea(const Point2f q[4]) {
    double acc = 0.0;
    for (int i = 0; i < 4; ++i) {
        const Point2f& a = q[i];
        const Point2f& b = q[(i + 1) % 4];
        acc += static_cast<double>(a.x) * b.y - static_cast<double>(b.x) * a.y;
    }
    return static_cast<float>(std::abs(acc) * 0.5);
}

DocumentQuad DetectDocumentQuad(const GrayImage& src, const DocumentDetectionOptions& options) {
    DocumentQuad best;
    if (!src.Valid()) {
        return best;
    }

    // Work on a downscaled copy for speed; remember the scale to map back.
    float scale = 1.0f;
    GrayImage work = src;
    const int max_dim = std::max(src.width, src.height);
    if (max_dim > options.max_analysis_dimension) {
        scale = static_cast<float>(options.max_analysis_dimension) / max_dim;
        work = ResizeBilinear(src, static_cast<int>(src.width * scale), static_cast<int>(src.height * scale));
    }

    const GrayImage blurred = GaussianBlur(work, 1.6f);
    GrayImage edges = CannyEdges(blurred, options.canny_low, options.canny_high);
    edges = MorphClose(edges, 1);

    const std::vector<Contour> contours = FindContours(edges);
    const float image_area = static_cast<float>(work.width) * work.height;

    float best_score = 0.0f;
    for (const Contour& contour : contours) {
        const float perimeter = contour.Perimeter();
        if (perimeter < 40.0f) {
            continue;
        }
        const float epsilon = perimeter * options.approx_epsilon_fraction;
        std::vector<Point2f> approx = ApproxPolygon(contour.points, epsilon, true);
        if (approx.size() != 4) {
            continue;
        }
        Contour quad_contour{approx, true};
        const float area = static_cast<float>(std::abs(quad_contour.Area()));
        if (area < image_area * options.min_quad_area_fraction) {
            continue;
        }
        // Convexity: all cross products of consecutive edges share a sign.
        int positive = 0;
        int negative = 0;
        for (int i = 0; i < 4; ++i) {
            const Point2f& a = approx[i];
            const Point2f& b = approx[(i + 1) % 4];
            const Point2f& c = approx[(i + 2) % 4];
            const float cross = (b.x - a.x) * (c.y - b.y) - (b.y - a.y) * (c.x - b.x);
            if (cross > 0.0f) {
                ++positive;
            } else if (cross < 0.0f) {
                ++negative;
            }
        }
        if (positive != 0 && negative != 0) {
            continue;  // not convex
        }
        // Rectangularity: ratio of quad area to its hull area (1.0 = perfectly
        // convex quadrilateral, still tolerant of slight perspective noise)
        // combined with relative size — larger, fuller quads win.
        const float fill = area / image_area;
        const float score = fill * (perimeter / (4.0f * std::sqrt(area) + 1e-6f));  // favors rectangular aspect
        if (score > best_score) {
            best_score = score;
            for (int i = 0; i < 4; ++i) {
                best.corners[i] = {approx[i].x / scale, approx[i].y / scale};
            }
            best.valid = true;
        }
    }

    if (!best.valid) {
        return best;
    }
    OrderCornersTLTRBRBL(best.corners);
    // Confidence: saturating function of relative area.
    best.confidence = std::clamp(best_score * 4.0f, 0.0f, 1.0f);
    return best;
}

static void DocumentOutputSize(const Point2f corners[4], int& out_w, int& out_h, int req_w, int req_h) {
    if (req_w > 0 && req_h > 0) {
        out_w = req_w;
        out_h = req_h;
        return;
    }
    const float width_a = std::hypot(corners[2].x - corners[3].x, corners[2].y - corners[3].y);
    const float width_b = std::hypot(corners[1].x - corners[0].x, corners[1].y - corners[0].y);
    const float height_a = std::hypot(corners[1].x - corners[2].x, corners[1].y - corners[2].y);
    const float height_b = std::hypot(corners[0].x - corners[3].x, corners[0].y - corners[3].y);
    out_w = std::max(1, static_cast<int>(std::max(width_a, width_b)));
    out_h = std::max(1, static_cast<int>(std::max(height_a, height_b)));
}

template <typename ImageT>
static ImageT ExtractDocumentImpl(const ImageT& src, const DocumentQuad& quad, int out_w, int out_h) {
    int w = 0;
    int h = 0;
    DocumentOutputSize(quad.corners, w, h, out_w, out_h);
    Point2f dst[4] = {{0.0f, 0.0f},
                      {static_cast<float>(w - 1), 0.0f},
                      {static_cast<float>(w - 1), static_cast<float>(h - 1)},
                      {0.0f, static_cast<float>(h - 1)}};
    Matrix3x3 forward;
    ImageT empty;
    if (!HomographyFrom4Points(quad.corners, dst, forward)) {
        return empty;
    }
    Matrix3x3 inverse;
    if (!InvertHomography(forward, inverse)) {
        return empty;
    }
    return WarpPerspective(src, inverse, w, h);
}

RgbaImage ExtractDocument(const RgbaImage& src, const DocumentQuad& quad, int out_w, int out_h) {
    return ExtractDocumentImpl(src, quad, out_w, out_h);
}

GrayImage ExtractDocument(const GrayImage& src, const DocumentQuad& quad, int out_w, int out_h) {
    return ExtractDocumentImpl(src, quad, out_w, out_h);
}

DocumentQuad SnapQuadToEdges(const GrayImage& edges, const DocumentQuad& user_quad, float snap_radius) {
    DocumentQuad result = user_quad;
    result.valid = user_quad.valid;
    if (!edges.Valid()) {
        return result;
    }
    for (int corner = 0; corner < 4; ++corner) {
        const float cx = user_quad.corners[corner].x;
        const float cy = user_quad.corners[corner].y;
        float best_x = cx;
        float best_y = cy;
        float best_d = snap_radius;
        const int x0 = std::max(0, static_cast<int>(cx - snap_radius));
        const int y0 = std::max(0, static_cast<int>(cy - snap_radius));
        const int x1 = std::min(edges.width - 1, static_cast<int>(cx + snap_radius));
        const int y1 = std::min(edges.height - 1, static_cast<int>(cy + snap_radius));
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                if (edges.At(x, y) == 0) {
                    continue;
                }
                const float d = std::hypot(x - cx, y - cy);
                if (d < best_d) {
                    best_d = d;
                    best_x = static_cast<float>(x);
                    best_y = static_cast<float>(y);
                }
            }
        }
        result.corners[corner] = {best_x, best_y};
    }
    return result;
}

}  // namespace XER::MVE
