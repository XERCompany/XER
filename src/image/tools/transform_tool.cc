#include "transform_tool.h"
#include "wrapper/skia/skia_engine_bridge.h"
#include <cstring>
#include <algorithm>
#include <cmath>

namespace image {

ImageBuffer TransformTool::ResizeNN(const ImageBuffer& img, int nw, int nh) {
    if (!img.IsValid() || nw<=0 || nh<=0) return {};
    int bpp = BytesPerPixel(img.Format());
    ImageBuffer out(nw, nh, img.Format(), img.GetColorSpace());
    const uint8_t* s = img.Data();
    uint8_t* d = out.Data();
    for (int y=0;y<nh;++y) {
        int sy = y * img.Height() / nh;
        for (int x=0;x<nw;++x) {
            int sx = x * img.Width() / nw;
            std::memcpy(d+(y*nw+x)*bpp, s+(sy*img.Width()+sx)*bpp, bpp);
        }
    }
    return out;
}

ImageBuffer TransformTool::Resize(const ImageBuffer& img, int nw, int nh) {
    if (!XER::Bridge::Skia::IsAvailable())
        return ResizeNN(img, nw, nh);
    if (!img.IsValid() || nw<=0 || nh<=0) return {};
    int sw=img.Width(), sh=img.Height();
    // Use Skia RasterDrawImage: dst starts blank, draw src scaled into it
    std::vector<uint32_t> src_px(sw*sh), dst_px(nw*nh, 0);
    const uint8_t* d=img.Data();
    for (int i=0;i<sw*sh;++i)
        src_px[i]=XER::Bridge::Skia::MakeColorRGBA(d[i*4+0],d[i*4+1],d[i*4+2],d[i*4+3]);
    XER::Bridge::Skia::RasterDrawImage(&dst_px, nw, nh,
                                           src_px, sw, sh,
                                           0, 0, "src");
    ImageBuffer out(nw, nh, img.Format(), img.GetColorSpace());
    uint8_t* od = out.Data();
    for (int i=0;i<nw*nh;++i) {
        uint32_t c=dst_px[i];
        od[i*4+0]=(c>>24)&0xFF; od[i*4+1]=(c>>16)&0xFF;
        od[i*4+2]=(c>>8)&0xFF;  od[i*4+3]=c&0xFF;
    }
    return out;
}

ImageBuffer TransformTool::FitInto(const ImageBuffer& img, int max_w, int max_h) {
    if (!img.IsValid()) return {};
    float sx = static_cast<float>(max_w) / img.Width();
    float sy = static_cast<float>(max_h) / img.Height();
    float s  = std::min(sx, sy);
    return Resize(img, static_cast<int>(img.Width()*s),
                       static_cast<int>(img.Height()*s));
}

ImageBuffer TransformTool::Affine(const ImageBuffer& img,
                                   float a, float b, float c,
                                   float d, float e, float f,
                                   int out_w, int out_h) {
    if (!img.IsValid()) return {};
    int sw=img.Width(), sh=img.Height(), bpp=BytesPerPixel(img.Format());
    ImageBuffer out(out_w, out_h, img.Format(), img.GetColorSpace());
    out.Clear(0, 0, 0, 0);
    const uint8_t* src=img.Data();
    uint8_t* dst=out.Data();
    // Inverse mapping
    float det = a*e - b*d;
    if (std::abs(det) < 1e-7f) return out;
    float ia=(e/det), ib=(-b/det), ic=(b*f-e*c)/det;
    float id=(-d/det), ie=(a/det), iif=(d*c-a*f)/det;
    for (int oy=0;oy<out_h;++oy) for (int ox=0;ox<out_w;++ox) {
        float sx2=ia*ox+ib*oy+ic, sy2=id*ox+ie*oy+iif;
        int px=static_cast<int>(sx2+0.5f), py=static_cast<int>(sy2+0.5f);
        if (px>=0&&px<sw&&py>=0&&py<sh)
            std::memcpy(dst+(oy*out_w+ox)*bpp, src+(py*sw+px)*bpp, bpp);
    }
    return out;
}

}  // namespace image

namespace image {

namespace {

ImageBuffer Remap(const ImageBuffer& img, int nw, int nh, int (*sx_of)(int,int,int,int), int (*sy_of)(int,int,int,int)) {
    if (!img.IsValid()) return {};
    const int bpp = BytesPerPixel(img.Format());
    ImageBuffer out(nw, nh, img.Format(), img.GetColorSpace());
    const int w = img.Width(), h = img.Height();
    const uint8_t* s = img.Data();
    uint8_t* d = out.Data();
    for (int y = 0; y < nh; ++y)
        for (int x = 0; x < nw; ++x)
            std::memcpy(d + (y * nw + x) * bpp, s + (sy_of(x, y, w, h) * w + sx_of(x, y, w, h)) * bpp, bpp);
    return out;
}

int R90x(int x, int y, int w, int) { return y; }
int R90y(int x, int, int, int h) { return h - 1 - x; }
int R180x(int x, int, int w, int) { return w - 1 - x; }
int R180y(int, int y, int, int h) { return h - 1 - y; }
int R270x(int, int y, int w, int) { return w - 1 - y; }
int R270y(int x, int, int, int) { return x; }
int FHx(int x, int, int w, int) { return w - 1 - x; }
int FHy(int, int y, int, int) { return y; }

}  // namespace

ImageBuffer TransformTool::Rotate90(const ImageBuffer& img) {
    return Remap(img, img.Height(), img.Width(), R90x, R90y);
}
ImageBuffer TransformTool::Rotate180(const ImageBuffer& img) {
    return Remap(img, img.Width(), img.Height(), R180x, R180y);
}
ImageBuffer TransformTool::Rotate270(const ImageBuffer& img) {
    return Remap(img, img.Height(), img.Width(), R270x, R270y);
}
ImageBuffer TransformTool::FlipHorizontal(const ImageBuffer& img) {
    return Remap(img, img.Width(), img.Height(), FHx, FHy);
}

ImageBuffer TransformTool::Crop(const ImageBuffer& img, int x, int y, int w, int h) {
    if (!img.IsValid()) return {};
    x = std::clamp(x, 0, img.Width() - 1);
    y = std::clamp(y, 0, img.Height() - 1);
    w = std::clamp(w, 1, img.Width() - x);
    h = std::clamp(h, 1, img.Height() - y);
    const int bpp = BytesPerPixel(img.Format());
    ImageBuffer out(w, h, img.Format(), img.GetColorSpace());
    for (int row = 0; row < h; ++row) {
        std::memcpy(out.Data() + row * w * bpp,
                    img.Data() + ((y + row) * img.Width() + x) * bpp,
                    static_cast<size_t>(w) * bpp);
    }
    return out;
}

ImageBuffer TransformTool::Straighten(const ImageBuffer& img, float degrees) {
    if (!img.IsValid()) return {};
    const int w = img.Width(), h = img.Height();
    const float rad = degrees * 3.14159265358979f / 180.0f;
    // Bilinear rotation about the centre into a same-size canvas.
    ImageBuffer rotated = Affine(img,
        std::cos(rad), -std::sin(rad), (w - w * std::cos(rad) + h * std::sin(rad)) / 2.0f,
        std::sin(rad),  std::cos(rad), (h - w * std::sin(rad) - h * std::cos(rad)) / 2.0f,
        w, h);
    // Largest axis-aligned rectangle inscribed in the rotated frame.
    const float abs_cos = std::fabs(std::cos(rad)), abs_sin = std::fabs(std::sin(rad));
    if (abs_sin < 1e-4f || abs_cos < 1e-4f) return rotated;
    // For a w×h rectangle rotated by theta, the inscribed crop dimensions
    // (when aspect preserved) solve the standard envelope equations.
    const float denom = 2.0f * abs_sin * abs_cos - 1.0f;
    float cw, chh;
    if (std::fabs(denom) < 1e-4f) {
        cw = w * abs_cos;  // degenerate 45-degree case: use the inscribed square-ish
        chh = h * abs_cos;
    } else {
        cw = (w * abs_cos - h * abs_sin) / std::fabs(denom);
        chh = (h * abs_cos - w * abs_sin) / std::fabs(denom);
    }
    // Never exceed the rotated canvas; clamp to something sane.
    cw = std::min<float>(cw, w);
    chh = std::min<float>(chh, h);
    const int iw = std::max(1, static_cast<int>(cw));
    const int ih = std::max(1, static_cast<int>(chh));
    return Crop(rotated, (w - iw) / 2, (h - ih) / 2, iw, ih);
}

}  // namespace image
