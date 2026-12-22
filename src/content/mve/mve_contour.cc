#include "mve_contour.h"

#include <algorithm>
#include <cmath>

namespace XER::MVE {

float Contour::Perimeter() const {
    if (points.size() < 2) {
        return 0.0f;
    }
    float total = 0.0f;
    const size_t n = points.size();
    const size_t limit = closed ? n : n - 1;
    for (size_t i = 0; i < limit; ++i) {
        const Point2f& a = points[i];
        const Point2f& b = points[(i + 1) % n];
        total += std::hypot(b.x - a.x, b.y - a.y);
    }
    return total;
}

double Contour::Area() const {
    if (points.size() < 3) {
        return 0.0;
    }
    double acc = 0.0;
    const size_t n = points.size();
    for (size_t i = 0; i < n; ++i) {
        const Point2f& a = points[i];
        const Point2f& b = points[(i + 1) % n];
        acc += static_cast<double>(a.x) * b.y - static_cast<double>(b.x) * a.y;
    }
    return acc * 0.5;
}

// Moore-neighbor tracing with Jacob's stopping criterion. Simpler and more
// robust to implement correctly than full Suzuki-Abe with hierarchy, and
// sufficient for outer-contour extraction on cleaned binary images.
static bool TraceContour(const GrayImage& binary, int start_x, int start_y,
                         std::vector<uint8_t>& visited, Contour& out) {
    const int w = binary.width;
    const int h = binary.height;
    auto fg = [&](int x, int y) -> bool {
        return x >= 0 && y >= 0 && x < w && y < h && binary.At(x, y) != 0;
    };
    // 8-neighborhood clockwise starting from west.
    static const int dx[8] = {-1, -1, 0, 1, 1, 1, 0, -1};
    static const int dy[8] = {0, -1, -1, -1, 0, 1, 1, 1};

    out.points.clear();
    int cx = start_x;
    int cy = start_y;
    size_t guard = static_cast<size_t>(w) * h * 4;
    const int sx = start_x;
    const int sy = start_y;
    bool first = true;
    // FindContours starts at a foreground pixel with a background neighbor
    // to the west. Enter from the west so the first sweep follows the
    // outside edge instead of stepping diagonally into a filled component.
    int prev_dir = 4;

    while (guard-- > 0) {
        out.points.push_back({static_cast<float>(cx), static_cast<float>(cy)});
        visited[static_cast<size_t>(cy) * w + cx] = 1;

        // Scan neighbors clockwise starting from the direction after the one
        // we came from (backtrack + 1 mod 8).
        bool found = false;
        for (int step = 0; step < 8; ++step) {
            const int dir = (prev_dir + 4 + 1 + step) % 8;  // reverse, then clockwise
            const int nx = cx + dx[dir];
            const int ny = cy + dy[dir];
            if (fg(nx, ny)) {
                prev_dir = dir;
                cx = nx;
                cy = ny;
                found = true;
                break;
            }
        }
        if (!found) {
            break;  // isolated pixel
        }
        if (!first && cx == sx && cy == sy) {
            break;
        }
        first = false;
    }
    return out.points.size() >= 3;
}

std::vector<Contour> FindContours(const GrayImage& binary) {
    std::vector<Contour> result;
    const int w = binary.width;
    const int h = binary.height;
    if (!binary.Valid()) {
        return result;
    }
    std::vector<uint8_t> visited(static_cast<size_t>(w) * h, 0);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const size_t idx = static_cast<size_t>(y) * w + x;
            if (binary.pixels[idx] == 0 || visited[idx]) {
                continue;
            }
            // Outer-border start: foreground pixel whose west neighbor is
            // background or image edge.
            const bool west_bg = (x == 0) || binary.At(x - 1, y) == 0;
            if (!west_bg) {
                continue;
            }
            Contour c;
            if (TraceContour(binary, x, y, visited, c)) {
                result.push_back(std::move(c));
            }
        }
    }
    return result;
}

static float PointLineDistance(const Point2f& p, const Point2f& a, const Point2f& b) {
    const float dx = b.x - a.x;
    const float dy = b.y - a.y;
    const float len_sq = dx * dx + dy * dy;
    if (len_sq < 1e-9f) {
        return std::hypot(p.x - a.x, p.y - a.y);
    }
    const float t = std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / len_sq, 0.0f, 1.0f);
    const float proj_x = a.x + t * dx;
    const float proj_y = a.y + t * dy;
    return std::hypot(p.x - proj_x, p.y - proj_y);
}

static void DpRecurse(const std::vector<Point2f>& pts, size_t first, size_t last,
                      float epsilon, std::vector<uint8_t>& keep) {
    if (last <= first + 1) {
        return;
    }
    float max_dist = 0.0f;
    size_t max_idx = first;
    for (size_t i = first + 1; i < last; ++i) {
        const float d = PointLineDistance(pts[i], pts[first], pts[last]);
        if (d > max_dist) {
            max_dist = d;
            max_idx = i;
        }
    }
    if (max_dist > epsilon) {
        keep[max_idx] = 1;
        DpRecurse(pts, first, max_idx, epsilon, keep);
        DpRecurse(pts, max_idx, last, epsilon, keep);
    }
}

std::vector<Point2f> ApproxPolygon(const std::vector<Point2f>& poly, float epsilon, bool closed) {
    if (poly.size() < 3) {
        return poly;
    }
    std::vector<Point2f> work = poly;
    if (closed) {
        // For closed rings, start the recursion at the point farthest from
        // the centroid so the seam does not bias the simplification.
        float cx = 0.0f;
        float cy = 0.0f;
        for (const auto& p : poly) {
            cx += p.x;
            cy += p.y;
        }
        cx /= poly.size();
        cy /= poly.size();
        size_t farthest = 0;
        float best = -1.0f;
        for (size_t i = 0; i < poly.size(); ++i) {
            const float d = std::hypot(poly[i].x - cx, poly[i].y - cy);
            if (d > best) {
                best = d;
                farthest = i;
            }
        }
        std::rotate(work.begin(), work.begin() + static_cast<long>(farthest), work.end());
        work.push_back(work.front());
    }
    std::vector<uint8_t> keep(work.size(), 0);
    keep.front() = 1;
    keep.back() = 1;
    DpRecurse(work, 0, work.size() - 1, epsilon, keep);
    std::vector<Point2f> out;
    for (size_t i = 0; i < work.size(); ++i) {
        if (keep[i]) {
            out.push_back(work[i]);
        }
    }
    if (closed && out.size() > 1 && out.front().x == out.back().x && out.front().y == out.back().y) {
        out.pop_back();
    }
    return out;
}

std::vector<Point2f> ConvexHull(std::vector<Point2f> points) {
    if (points.size() < 3) {
        return points;
    }
    std::sort(points.begin(), points.end(), [](const Point2f& a, const Point2f& b) {
        return a.x < b.x || (a.x == b.x && a.y < b.y);
    });
    auto cross = [](const Point2f& o, const Point2f& a, const Point2f& b) {
        return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
    };
    std::vector<Point2f> hull;
    // Lower hull.
    for (const auto& p : points) {
        while (hull.size() >= 2 && cross(hull[hull.size() - 2], hull[hull.size() - 1], p) <= 0.0f) {
            hull.pop_back();
        }
        hull.push_back(p);
    }
    // Upper hull.
    const size_t lower_size = hull.size();
    for (size_t i = points.size() - 1; i-- > 0;) {
        const auto& p = points[i];
        while (hull.size() > lower_size && cross(hull[hull.size() - 2], hull[hull.size() - 1], p) <= 0.0f) {
            hull.pop_back();
        }
        hull.push_back(p);
    }
    if (!hull.empty()) {
        hull.pop_back();  // last point duplicates the first
    }
    return hull;
}

}  // namespace XER::MVE
