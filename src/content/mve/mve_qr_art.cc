#include "mve_qr_art.h"

#include "mve_qr_encode.h"

#include <algorithm>
#include <cmath>

namespace XER::MVE {

namespace {

struct Painter {
    RgbaImage& img;
    void BlendPixel(int x, int y, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
        if (x < 0 || y < 0 || x >= img.width || y >= img.height) return;
        uint8_t* px = img.Pixel(x, y);
        const int inv = 255 - a;
        px[0] = static_cast<uint8_t>((r * a + px[0] * inv + 127) / 255);
        px[1] = static_cast<uint8_t>((g * a + px[1] * inv + 127) / 255);
        px[2] = static_cast<uint8_t>((b * a + px[2] * inv + 127) / 255);
        px[3] = 255;
    }
    void FillCircle(float cx, float cy, float radius, uint8_t r, uint8_t g, uint8_t b) {
        const int x0 = static_cast<int>(cx - radius - 1), x1 = static_cast<int>(cx + radius + 1);
        const int y0 = static_cast<int>(cy - radius - 1), y1 = static_cast<int>(cy + radius + 1);
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                const float d = std::hypot(x - cx, y - cy);
                // Anti-aliased edge over one pixel.
                const float coverage = std::clamp(radius - d + 0.5f, 0.0f, 1.0f);
                if (coverage > 0.0f) {
                    BlendPixel(x, y, r, g, b, static_cast<uint8_t>(coverage * 255));
                }
            }
        }
    }
    void FillRoundedRect(float x0, float y0, float x1, float y1, float radius,
                         uint8_t r, uint8_t g, uint8_t b) {
        const int ix0 = static_cast<int>(x0 - 1), ix1 = static_cast<int>(x1 + 1);
        const int iy0 = static_cast<int>(y0 - 1), iy1 = static_cast<int>(y1 + 1);
        for (int y = iy0; y <= iy1; ++y) {
            for (int x = ix0; x <= ix1; ++x) {
                // Distance to the rounded rect interior.
                const float qx = std::max({x0 + radius - x, 0.0f, x - (x1 - radius)});
                const float qy = std::max({y0 + radius - y, 0.0f, y - (y1 - radius)});
                float d;
                if (qx == 0.0f && qy == 0.0f) {
                    d = -1.0f;  // inside the straight region
                } else {
                    d = std::hypot(qx, qy) - radius;
                }
                const float coverage = std::clamp(0.5f - d, 0.0f, 1.0f);
                if (coverage > 0.0f) {
                    BlendPixel(x, y, r, g, b, static_cast<uint8_t>(coverage * 255));
                }
            }
        }
    }
    void StrokeCircle(float cx, float cy, float radius, float width, uint8_t r, uint8_t g, uint8_t b) {
        const int x0 = static_cast<int>(cx - radius - width), x1 = static_cast<int>(cx + radius + width);
        const int y0 = static_cast<int>(cy - radius - width), y1 = static_cast<int>(cy + radius + width);
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                const float d = std::abs(std::hypot(x - cx, y - cy) - radius);
                const float coverage = std::clamp(width / 2 - d + 0.5f, 0.0f, 1.0f);
                if (coverage > 0.0f) {
                    BlendPixel(x, y, r, g, b, static_cast<uint8_t>(coverage * 255));
                }
            }
        }
    }
};

// Is this module inside a 7x7 finder square itself? Only those cells are
// replaced by the circular ring rendering — row/column 8 carries format
// information and must render as normal data modules or the symbol becomes
// unreadable.
bool InFinderArea(int x, int y, int dim) {
    const bool left = x < 7, right = x >= dim - 7;
    const bool top = y < 7, bottom = y >= dim - 7;
    return (left && top) || (right && top) || (left && bottom);
}

}  // namespace

RgbaImage RenderQrArt(const std::vector<uint8_t>& modules, int dimension,
                      const QrArtOptions& options) {
    if (dimension < 21 || dimension > 177 || dimension % 4 != 1 ||
        modules.size() < static_cast<size_t>(dimension * dimension) ||
        options.scale <= 0 || options.quiet_modules < 0 ||
        dimension + 2LL * options.quiet_modules > 16384 / options.scale) return {};
    const int total = dimension + options.quiet_modules * 2;
    const int size = total * options.scale;
    RgbaImage img(size, size);
    // Background: scaled artwork backdrop or flat bg color.
    if (options.backdrop && options.backdrop->Valid()) {
        const RgbaImage& art = *options.backdrop;
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                // Bilinear sample of the artwork stretched over the canvas.
                const float ax = (x + 0.5f) / size * art.width - 0.5f;
                const float ay = (y + 0.5f) / size * art.height - 0.5f;
                const int x0 = std::clamp(static_cast<int>(ax), 0, art.width - 1);
                const int y0 = std::clamp(static_cast<int>(ay), 0, art.height - 1);
                const int x1 = std::clamp(x0 + 1, 0, art.width - 1);
                const int y1 = std::clamp(y0 + 1, 0, art.height - 1);
                const float fx = std::clamp(ax - x0, 0.0f, 1.0f);
                const float fy = std::clamp(ay - y0, 0.0f, 1.0f);
                uint8_t* px = &img.pixels[(static_cast<size_t>(y) * size + x) * 4];
                for (int c = 0; c < 3; ++c) {
                    const float v00 = art.pixels[(static_cast<size_t>(y0) * art.width + x0) * 4 + c];
                    const float v10 = art.pixels[(static_cast<size_t>(y0) * art.width + x1) * 4 + c];
                    const float v01 = art.pixels[(static_cast<size_t>(y1) * art.width + x0) * 4 + c];
                    const float v11 = art.pixels[(static_cast<size_t>(y1) * art.width + x1) * 4 + c];
                    const float v = (v00 * (1 - fx) + v10 * fx) * (1 - fy) + (v01 * (1 - fx) + v11 * fx) * fy;
                    px[c] = static_cast<uint8_t>(std::clamp<int>(static_cast<int>(v + 0.5f), 0, 255));
                }
                px[3] = 255;
            }
        }
    } else {
        for (size_t i = 0; i < img.pixels.size(); i += 4) {
            img.pixels[i] = options.bg_r;
            img.pixels[i + 1] = options.bg_g;
            img.pixels[i + 2] = options.bg_b;
            img.pixels[i + 3] = 255;
        }
    }
    Painter painter{img};
    const float s = static_cast<float>(options.scale);
    const float quiet = static_cast<float>(options.quiet_modules) * s;

    auto fg_at = [&](int y, uint8_t& r, uint8_t& g, uint8_t& b) {
        if (!options.use_gradient) {
            r = options.fg_r;
            g = options.fg_g;
            b = options.fg_b;
            return;
        }
        const float t = static_cast<float>(y) / std::max(1, dimension - 1);
        r = static_cast<uint8_t>(options.fg_r + (options.grad_r - options.fg_r) * t);
        g = static_cast<uint8_t>(options.fg_g + (options.grad_g - options.fg_g) * t);
        b = static_cast<uint8_t>(options.fg_b + (options.grad_b - options.fg_b) * t);
    };

    // Data modules (finder areas handled separately).
    for (int y = 0; y < dimension; ++y) {
        for (int x = 0; x < dimension; ++x) {
            if (!modules[static_cast<size_t>(y) * dimension + x]) continue;
            if (options.circular_finders && InFinderArea(x, y, dimension)) continue;
            uint8_t r, g, b;
            fg_at(y, r, g, b);
            const float cx = quiet + (x + 0.5f) * s;
            const float cy = quiet + (y + 0.5f) * s;
            switch (options.style) {
                case QrArtStyle::kSquare:
                    painter.FillRoundedRect(cx - s / 2, cy - s / 2, cx + s / 2, cy + s / 2, 0.0f, r, g, b);
                    break;
                case QrArtStyle::kDots:
                    painter.FillCircle(cx, cy, s * 0.35f, r, g, b);
                    break;
                case QrArtStyle::kRounded:
                    painter.FillRoundedRect(cx - s * 0.45f, cy - s * 0.45f, cx + s * 0.45f, cy + s * 0.45f, s * 0.18f, r, g, b);
                    break;
                case QrArtStyle::kLiquid:
                    painter.FillCircle(cx, cy, s * 0.48f, r, g, b);
                    break;
                case QrArtStyle::kRingsOnly:
                    painter.StrokeCircle(cx, cy, s * 0.28f, s * 0.12f, r, g, b);
                    break;
            }
        }
    }

    // Backdrop mode: pull light modules back toward bg so decode contrast
    // survives the artwork. Dark modules keep their solid fg shapes; the
    // light cells (and quiet zone) blend toward the flat bg color.
    if (options.backdrop && options.backdrop->Valid()) {
        const float blend = std::clamp(options.backdrop_lighten, 0.0f, 1.0f);
        for (int my = -options.quiet_modules; my < dimension + options.quiet_modules; ++my) {
            for (int mx = -options.quiet_modules; mx < dimension + options.quiet_modules; ++mx) {
                const bool inside = mx >= 0 && mx < dimension && my >= 0 && my < dimension;
                const bool dark = inside && modules[static_cast<size_t>(my) * dimension + mx];
                if (dark) continue;  // module shapes already painted in fg
                // Finder cells flatten fully to bg — detection contrast is
                // non-negotiable there even in artwork mode.
                const bool finder = inside && options.circular_finders && InFinderArea(mx, my, dimension);
                const float b = finder ? 1.0f : blend;
                const int cell_x0 = static_cast<int>((mx + options.quiet_modules) * s);
                const int cell_y0 = static_cast<int>((my + options.quiet_modules) * s);
                for (int y = cell_y0; y < cell_y0 + s && y < size; ++y) {
                    for (int x = cell_x0; x < cell_x0 + s && x < size; ++x) {
                        if (x < 0 || y < 0) continue;
                        uint8_t* px = &img.pixels[(static_cast<size_t>(y) * size + x) * 4];
                        px[0] = static_cast<uint8_t>(px[0] * (1 - b) + options.bg_r * b);
                        px[1] = static_cast<uint8_t>(px[1] * (1 - b) + options.bg_g * b);
                        px[2] = static_cast<uint8_t>(px[2] * (1 - b) + options.bg_b * b);
                    }
                }
            }
        }
    }


    // Finder patterns.
    const int finder_origins[3][2] = {{0, 0}, {dimension - 7, 0}, {0, dimension - 7}};
    for (const auto& fo : finder_origins) {
        uint8_t r, g, b;
        fg_at(fo[1] + 3, r, g, b);
        if (options.circular_finders) {
            // Ring aesthetic: outer ring, white gap ring, solid core disc —
            // circle centers at module (3.5, 3.5) of the 7x7 finder.
            const float cx = quiet + (fo[0] + 3.5f) * s;
            const float cy = quiet + (fo[1] + 3.5f) * s;
            painter.StrokeCircle(cx, cy, s * 3.0f, s * 0.95f, r, g, b);
            painter.FillCircle(cx, cy, s * 1.35f, r, g, b);
        } else {
            for (int dy = 0; dy < 7; ++dy) {
                for (int dx = 0; dx < 7; ++dx) {
                    const int mx = fo[0] + dx, my = fo[1] + dy;
                    if (!modules[static_cast<size_t>(my) * dimension + mx]) continue;
                    const float cx = quiet + (mx + 0.5f) * s;
                    const float cy = quiet + (my + 0.5f) * s;
                    painter.FillRoundedRect(cx - s / 2, cy - s / 2, cx + s / 2, cy + s / 2, 0.0f, r, g, b);
                }
            }
        }
    }

    // Center logo with backing plate.
    if (options.logo && options.logo->Valid()) {
        const float plate = size * (options.logo_fraction + 0.04f);
        const float cx = size / 2.0f, cy = size / 2.0f;
        painter.FillRoundedRect(cx - plate / 2, cy - plate / 2, cx + plate / 2, cy + plate / 2,
                                plate * 0.15f, options.bg_r, options.bg_g, options.bg_b);
        const float logo_side = size * options.logo_fraction;
        const int lw = std::max(1, static_cast<int>(logo_side));
        const int lh = std::max(1, static_cast<int>(logo_side * options.logo->height / options.logo->width));
        const RgbaImage scaled = ResizeBilinear(*options.logo, lw, lh);
        const int ox = static_cast<int>(cx - lw / 2.0f), oy = static_cast<int>(cy - lh / 2.0f);
        for (int y = 0; y < lh; ++y) {
            for (int x = 0; x < lw; ++x) {
                const uint8_t* px = scaled.Pixel(x, y);
                painter.BlendPixel(ox + x, oy + y, px[0], px[1], px[2], px[3]);
            }
        }
    }
    return img;
}

RgbaImage EncodeQrArt(const std::string& text, const QrArtOptions& options, std::string* error_out) {
    QrEncodeOptions enc;
    // Logo cover-up needs maximum correction; H recovers ~30%.
    enc.ec_level = options.logo ? 3 : 1;
    std::vector<uint8_t> modules;
    int dim = 0;
    if (!EncodeQr(text, enc, &modules, &dim, error_out)) {
        return {};
    }
    return RenderQrArt(modules, dim, options);
}

}  // namespace XER::MVE
