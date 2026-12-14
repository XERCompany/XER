#pragma once

// PDF writer for scan/image pipelines — hand-written, no external
// dependency. Produces image-only documents: each page carries one Flate-
// compressed RGB image scaled to fit the page while preserving aspect.
// Complements the MuPDF-backed reader; writer output parses back through
// PdfDocument for round-trip verification.

#include <cstdint>
#include <string>
#include <vector>

namespace XER::Content::Pdf {

// Image compression for page content. kFlate is lossless but large on
// photographic scans; kJpeg (DCTDecode) is 10-20x smaller on photos.
enum class PdfImageCompression { kFlate, kJpeg };

struct PdfWriterOptions {
    // Page size in points (1/72 inch). A4 default.
    float page_width_pt = 595.0f;
    float page_height_pt = 842.0f;
    // Margin around the fitted image.
    float margin_pt = 18.0f;
    std::string title;
    std::string creator = "XER PDF Writer";
    PdfImageCompression compression = PdfImageCompression::kFlate;
    int jpeg_quality = 85;  // 1-100, applies to kJpeg only
    // Optional text stamped at the bottom-left margin of every page
    // (page numbers are appended automatically when stamp_page_numbers).
    bool stamp_page_numbers = false;
};

class PdfWriter {
public:
    explicit PdfWriter(PdfWriterOptions options = {});

    // Append one RGB24 image page. Pixels are row-major, 3 bytes per pixel.
    // Returns false on degenerate dimensions.
    bool AddPageRgb(const uint8_t* rgb, int width, int height);

    // Append a text-only page (e.g. a cover/summary). Lines render in
    // Helvetica from the top margin down; long lines are not wrapped.
    bool AddTextPage(const std::vector<std::string>& lines, float font_size = 12.0f);

    // Encode and write the document. Returns false when empty/unwritable.
    bool Save(const std::string& path, std::string* error_out = nullptr);

    int PageCount() const { return static_cast<int>(pages_.size()); }

private:
    struct Page {
        std::vector<uint8_t> rgb;
        int width = 0;
        int height = 0;
        bool text_only = false;
        std::vector<std::string> lines;
        float font_size = 12.0f;
    };
    PdfWriterOptions options_;
    std::vector<Page> pages_;
};

}  // namespace XER::Content::Pdf
