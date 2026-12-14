#pragma once

// Scan-to-PDF export: bridges rectified document scans (ExtractDocument
// output) into multi-page PDFs through the content layer's PdfWriter.

#include <string>
#include <vector>

#include "mve_image.h"

namespace XER::MVE {

struct ScanPdfOptions {
    float page_width_pt = 595.0f;   // A4
    float page_height_pt = 842.0f;
    float margin_pt = 18.0f;
    std::string title = "XER Scan";
    // Optional contrast enhancement before export — scans read better
    // with stretched contrast when the source is a photo of paper.
    bool enhance_contrast = true;
    // JPEG-compress page images (much smaller files for photos); falls
    // back to lossless Flate when libjpeg is not linked.
    bool jpeg = true;
    int jpeg_quality = 85;
};

// Export one scanned page (RGBA) — returns false on malformed input.
bool ExportScanPagePdf(const RgbaImage& scan, const std::string& path,
                       const ScanPdfOptions& options = {});

// Export a multi-page document; each image becomes one fitted page.
bool ExportScanPdf(const std::vector<RgbaImage>& scans, const std::string& path,
                   const ScanPdfOptions& options = {});

}  // namespace XER::MVE
