#include "mve_homography.h"

#include "cuda/mve_cuda.h"

#include <algorithm>
#include <cmath>

namespace XER::MVE {

bool Matrix3x3::Project(float x, float y, float& out_x, float& out_y) const {
    const double w = At(2, 0) * x + At(2, 1) * y + At(2, 2);
    if (std::abs(w) < 1e-12) {
        return false;
    }
    out_x = static_cast<float>((At(0, 0) * x + At(0, 1) * y + At(0, 2)) / w);
    out_y = static_cast<float>((At(1, 0) * x + At(1, 1) * y + At(1, 2)) / w);
    return true;
}

// Gaussian elimination with partial pivoting for a dense NxN system.
static bool SolveLinear(std::vector<std::vector<double>>& a, std::vector<double>& b, std::vector<double>& x) {
    const int n = static_cast<int>(b.size());
    for (int col = 0; col < n; ++col) {
        int pivot = col;
        for (int row = col + 1; row < n; ++row) {
            if (std::abs(a[row][col]) > std::abs(a[pivot][col])) {
                pivot = row;
            }
        }
        if (std::abs(a[pivot][col]) < 1e-12) {
            return false;
        }
        std::swap(a[pivot], a[col]);
        std::swap(b[pivot], b[col]);
        for (int row = col + 1; row < n; ++row) {
            const double factor = a[row][col] / a[col][col];
            for (int k = col; k < n; ++k) {
                a[row][k] -= factor * a[col][k];
            }
            b[row] -= factor * b[col];
        }
    }
    x.assign(n, 0.0);
    for (int row = n - 1; row >= 0; --row) {
        double acc = b[row];
        for (int k = row + 1; k < n; ++k) {
            acc -= a[row][k] * x[k];
        }
        x[row] = acc / a[row][row];
    }
    return true;
}

bool HomographyFrom4Points(const Point2f src[4], const Point2f dst[4], Matrix3x3& out) {
    // 8x8 system for the 8 free parameters (h33 fixed to 1).
    std::vector<std::vector<double>> a(8, std::vector<double>(8, 0.0));
    std::vector<double> b(8, 0.0);
    for (int i = 0; i < 4; ++i) {
        const double sx = src[i].x;
        const double sy = src[i].y;
        const double dx = dst[i].x;
        const double dy = dst[i].y;
        // Row for x'
        a[2 * i] = {sx, sy, 1.0, 0.0, 0.0, 0.0, -dx * sx, -dx * sy};
        b[2 * i] = dx;
        // Row for y'
        a[2 * i + 1] = {0.0, 0.0, 0.0, sx, sy, 1.0, -dy * sx, -dy * sy};
        b[2 * i + 1] = dy;
    }
    std::vector<double> x;
    if (!SolveLinear(a, b, x)) {
        return false;
    }
    out.m = {x[0], x[1], x[2], x[3], x[4], x[5], x[6], x[7], 1.0};
    return true;
}

bool InvertHomography(const Matrix3x3& h, Matrix3x3& out) {
    // Adjugate / determinant inverse for 3x3.
    const double a = h.At(0, 0), b = h.At(0, 1), c = h.At(0, 2);
    const double d = h.At(1, 0), e = h.At(1, 1), f = h.At(1, 2);
    const double g = h.At(2, 0), i = h.At(2, 1), j = h.At(2, 2);
    const double det = a * (e * j - f * i) - b * (d * j - f * g) + c * (d * i - e * g);
    if (std::abs(det) < 1e-12) {
        return false;
    }
    const double inv = 1.0 / det;
    out.At(0, 0) = (e * j - f * i) * inv;
    out.At(0, 1) = (c * i - b * j) * inv;
    out.At(0, 2) = (b * f - c * e) * inv;
    out.At(1, 0) = (f * g - d * j) * inv;
    out.At(1, 1) = (a * j - c * g) * inv;
    out.At(1, 2) = (c * d - a * f) * inv;
    out.At(2, 0) = (d * i - e * g) * inv;
    out.At(2, 1) = (b * g - a * i) * inv;
    out.At(2, 2) = (a * e - b * d) * inv;
    return true;
}

void OrderCornersTLTRBRBL(Point2f corners[4]) {
    // tl = smallest x+y, br = largest x+y, tr = smallest x-y... note the
    // standard heuristic uses difference y-x: tr has the smallest y-x? We use
    // the conventional sum/diff on (x+y) and (x-y): tr minimizes (y - x),
    // bl maximizes it — equivalently tr minimizes diff = x - y inverted.
    int tl = 0, br = 0, tr = 0, bl = 0;
    float min_sum = 1e30f, max_sum = -1e30f, min_diff = 1e30f, max_diff = -1e30f;
    for (int i = 0; i < 4; ++i) {
        const float sum = corners[i].x + corners[i].y;
        const float diff = corners[i].y - corners[i].x;
        if (sum < min_sum) { min_sum = sum; tl = i; }
        if (sum > max_sum) { max_sum = sum; br = i; }
        if (diff < min_diff) { min_diff = diff; tr = i; }
        if (diff > max_diff) { max_diff = diff; bl = i; }
    }
    const Point2f copy[4] = {corners[0], corners[1], corners[2], corners[3]};
    corners[0] = copy[tl];
    corners[1] = copy[tr];
    corners[2] = copy[br];
    corners[3] = copy[bl];
}

GrayImage WarpPerspective(const GrayImage& src, const Matrix3x3& inv_h, int dst_w, int dst_h) {
    GrayImage out(dst_w, dst_h);
    for (int y = 0; y < dst_h; ++y) {
        for (int x = 0; x < dst_w; ++x) {
            float sx = 0.0f;
            float sy = 0.0f;
            if (inv_h.Project(x + 0.5f, y + 0.5f, sx, sy)) {
                out.At(x, y) = static_cast<uint8_t>(std::clamp(SampleBilinear(src, sx, sy), 0.0f, 255.0f));
            }
        }
    }
    return out;
}

RgbaImage WarpPerspective(const RgbaImage& src, const Matrix3x3& inv_h, int dst_w, int dst_h) {
    if (src.Valid()) {
        // Matrix3x3 row-major m[3][3]; CUDA path wants the 8 coefficients
        // with the homogeneous divisor implied by m[2][2] = 1.
        double h[8] = {inv_h.At(0, 0), inv_h.At(0, 1), inv_h.At(0, 2),
                       inv_h.At(1, 0), inv_h.At(1, 1), inv_h.At(1, 2),
                       inv_h.At(2, 0), inv_h.At(2, 1)};
        RgbaImage gpu(dst_w, dst_h);
        if (Cuda::WarpRgba(src.pixels.data(), src.width, src.height,
                           gpu.pixels.data(), dst_w, dst_h, h)) {
            return gpu;
        }
    }
    RgbaImage out(dst_w, dst_h);
    for (int y = 0; y < dst_h; ++y) {
        for (int x = 0; x < dst_w; ++x) {
            float sx = 0.0f;
            float sy = 0.0f;
            if (inv_h.Project(x + 0.5f, y + 0.5f, sx, sy)) {
                SampleBilinearRgba(src, sx, sy, out.Pixel(x, y));
            }
        }
    }
    return out;
}

}  // namespace XER::MVE
