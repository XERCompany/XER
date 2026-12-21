#include "mve_document.h"

#include "mve_preprocess.h"

#include <algorithm>
#include <cmath>

namespace XER::MVE {

DocumentQuad DetectDocumentQuad(const GrayImage& src, const DocumentDetectionOptions& options) {
    DocumentQuad best;
    if (!src.Valid() || options.max_analysis_dimension < 2 || !(options.approx_epsilon_fraction > 0)) {
        return best;
    }

    // Work on a downscaled copy for speed; remember the scale to map back.
    float scale = 1.0f;
    GrayImage resized;
    const int max_dim = std::max(src.width, src.height);
    if (max_dim > options.max_analysis_dimension) {
        scale = static_cast<float>(options.max_analysis_dimension) / max_dim;
        resized = ResizeBilinear(src, std::max(1, static_cast<int>(src.width * scale)),
                                 std::max(1, static_cast<int>(src.height * scale)));
    }

    const GrayImage& work = resized.Valid() ? resized : src;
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
    if (!src.Valid() || !quad.valid || out_w < 0 || out_h < 0) return {};
    for (const auto& p : quad.corners) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || p.x < 0 || p.x > src.width ||
            p.y < 0 || p.y > src.height) return {};
    }
    int w = 0;
    int h = 0;
    DocumentOutputSize(quad.corners, w, h, out_w, out_h);
    if (w < 2 || h < 2 || !ImageArea(w, h)) return {};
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

RgbaImage PrepareDocument(const RgbaImage& src, const DocumentQuad& quad, DocumentMode mode) {
    auto page = ExtractDocument(src, quad);
    if (!page.Valid() || mode == DocumentMode::Color) return page;
    auto gray = RgbaToGray(page);
    if (mode == DocumentMode::Binary) gray = SauvolaThreshold(gray);
    for (size_t i = 0; i < gray.pixels.size(); ++i) {
        uint8_t* p = page.pixels.data() + i * 4;
        p[0] = p[1] = p[2] = gray.pixels[i];
    }
    return page;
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

namespace {

void PlotThick(RgbaImage& image, int x, int y, int thickness, uint8_t r, uint8_t g, uint8_t b) {
    const int half = thickness / 2;
    for (int dy = -half; dy <= half; ++dy) {
        for (int dx = -half; dx <= half; ++dx) {
            const int px = x + dx, py = y + dy;
            if (px >= 0 && py >= 0 && px < image.width && py < image.height) {
                uint8_t* p = image.Pixel(px, py);
                p[0] = r;
                p[1] = g;
                p[2] = b;
                p[3] = 255;
            }
        }
    }
}

void DrawLineSegment(RgbaImage& image, float x0, float y0, float x1, float y1,
                     int thickness, uint8_t r, uint8_t g, uint8_t b) {
    const float dx = x1 - x0, dy = y1 - y0;
    const int steps = std::max(1, static_cast<int>(std::max(std::abs(dx), std::abs(dy))));
    for (int i = 0; i <= steps; ++i) {
        const float t = static_cast<float>(i) / steps;
        PlotThick(image, static_cast<int>(std::lround(x0 + dx * t)),
                  static_cast<int>(std::lround(y0 + dy * t)), thickness, r, g, b);
    }
}

void FillDisc(RgbaImage& image, float cx, float cy, float radius, uint8_t r, uint8_t g, uint8_t b) {
    const int x0 = static_cast<int>(cx - radius), x1 = static_cast<int>(cx + radius);
    const int y0 = static_cast<int>(cy - radius), y1 = static_cast<int>(cy + radius);
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            if ((x - cx) * (x - cx) + (y - cy) * (y - cy) <= radius * radius) {
                if (x >= 0 && y >= 0 && x < image.width && y < image.height) {
                    uint8_t* p = image.Pixel(x, y);
                    p[0] = r;
                    p[1] = g;
                    p[2] = b;
                    p[3] = 255;
                }
            }
        }
    }
}

}  // namespace

void DrawPolyline(RgbaImage& image, const float points[][2], int count, bool closed,
                  uint8_t r, uint8_t g, uint8_t b, int thickness) {
    if (!image.Valid() || count < 2) {
        return;
    }
    for (int i = 0; i + 1 < count; ++i) {
        DrawLineSegment(image, points[i][0], points[i][1], points[i + 1][0], points[i + 1][1], thickness, r, g, b);
    }
    if (closed) {
        DrawLineSegment(image, points[count - 1][0], points[count - 1][1], points[0][0], points[0][1], thickness, r, g, b);
    }
}

void DrawDocumentFrame(RgbaImage& image, const DocumentQuad& quad,
                       uint8_t r, uint8_t g, uint8_t b, int thickness, bool corner_handles) {
    if (!image.Valid() || !quad.valid) {
        return;
    }
    float pts[4][2];
    for (int i = 0; i < 4; ++i) {
        pts[i][0] = quad.corners[i].x;
        pts[i][1] = quad.corners[i].y;
    }
    DrawPolyline(image, pts, 4, true, r, g, b, thickness);
    if (corner_handles) {
        for (int i = 0; i < 4; ++i) {
            FillDisc(image, quad.corners[i].x, quad.corners[i].y, thickness * 2.5f, r, g, b);
        }
    }
}

}  // namespace XER::MVE
