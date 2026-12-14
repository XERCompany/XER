#include "mve_scan_pdf.h"

#include <algorithm>
#include <cmath>

#include "content/pdf/pdf_writer.h"
#include "mve_preprocess.h"

namespace XER::MVE {

namespace {

// RGBA scan -> RGB24 with optional deshadow + per-channel contrast stretch.
// Paper photos are typically low-contrast in the highlights; stretching
// the 2nd..98th percentile luminance range to full scale makes print-scan
// output read like a flatbed scan.
std::vector<uint8_t> ScanToRgb24(const RgbaImage& scan, bool enhance) {
    const int w = scan.width, h = scan.height;
    // Photographed paper almost always carries illumination gradients;
    // divide them out before anything else (classical dilation+median
    // background estimation, no AI needed).
    const RgbaImage flat = Deshadow(scan);
    std::vector<uint8_t> rgb(static_cast<size_t>(w) * h * 3);
    for (size_t i = 0; i < static_cast<size_t>(w) * h; ++i) {
        rgb[i * 3 + 0] = flat.pixels[i * 4 + 0];
        rgb[i * 3 + 1] = flat.pixels[i * 4 + 1];
        rgb[i * 3 + 2] = flat.pixels[i * 4 + 2];
    }
    if (!enhance) return rgb;

    // Luminance histogram percentiles.
    int hist[256] = {};
    const size_t count = static_cast<size_t>(w) * h;
    for (size_t i = 0; i < count; ++i) {
        const int lum = (rgb[i * 3] * 77 + rgb[i * 3 + 1] * 150 + rgb[i * 3 + 2] * 29) >> 8;
        hist[lum]++;
    }
    const size_t lo_target = count / 50, hi_target = count - count / 50;
    int lo = 0, hi = 255;
    size_t acc = 0;
    for (int i = 0; i < 256; ++i) { acc += hist[i]; if (acc >= lo_target) { lo = i; break; } }
    acc = 0;
    for (int i = 0; i < 256; ++i) { acc += hist[i]; if (acc >= hi_target) { hi = i; break; } }
    if (hi - lo < 32) return rgb;  // nearly flat — stretching only amplifies noise
    const float scale = 255.0f / (hi - lo);
    for (uint8_t& v : rgb) {
        const float s = (v - lo) * scale;
        v = static_cast<uint8_t>(std::clamp(std::lround(s), 0L, 255L));
    }
    return rgb;
}

}  // namespace

bool ExportScanPdf(const std::vector<RgbaImage>& scans, const std::string& path,
                   const ScanPdfOptions& options) {
    if (scans.empty()) return false;
    XER::Content::Pdf::PdfWriterOptions pdf_opts;
    pdf_opts.page_width_pt = options.page_width_pt;
    pdf_opts.page_height_pt = options.page_height_pt;
    pdf_opts.margin_pt = options.margin_pt;
    pdf_opts.title = options.title;
    if (options.jpeg) {
        pdf_opts.compression = XER::Content::Pdf::PdfImageCompression::kJpeg;
        pdf_opts.jpeg_quality = options.jpeg_quality;
    }
    pdf_opts.stamp_page_numbers = true;
    XER::Content::Pdf::PdfWriter writer(pdf_opts);
    for (const RgbaImage& scan : scans) {
        if (!scan.Valid()) return false;
        const std::vector<uint8_t> rgb = ScanToRgb24(scan, options.enhance_contrast);
        if (!writer.AddPageRgb(rgb.data(), scan.width, scan.height)) return false;
    }
    return writer.Save(path);
}

bool ExportScanPagePdf(const RgbaImage& scan, const std::string& path,
                       const ScanPdfOptions& options) {
    return ExportScanPdf({scan}, path, options);
}

}  // namespace XER::MVE
