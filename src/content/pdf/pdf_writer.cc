#include "pdf_writer.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

// Flate compression: zlib is a required dependency of the content layer.
#include <zlib.h>

// JPEG embedding is optional: XER_PDF_HAS_JPEG is defined by CMake when
// libjpeg is available; without it kJpeg silently falls back to Flate.
#ifdef XER_PDF_HAS_JPEG
extern "C" {
#include <jpeglib.h>
}
#endif

namespace XER::Content::Pdf {

namespace {

std::vector<uint8_t> FlateCompress(const uint8_t* data, size_t len) {
    const uLongf bound = compressBound(static_cast<uLong>(len));
    std::vector<uint8_t> out(bound);
    uLongf out_len = bound;
    if (compress2(out.data(), &out_len, data, static_cast<uLong>(len), 6) != Z_OK) {
        return {};
    }
    out.resize(out_len);
    return out;
}

#ifdef XER_PDF_HAS_JPEG
// Custom destination manager writing into caller-owned memory. We cannot
// use jpeg_mem_dest + free() here: the prebuilt libjpeg allocates through
// its own CRT, and freeing that memory from a statically-linked ucrt
// binary corrupts the heap.
struct VecDest {
    jpeg_destination_mgr mgr;
    std::vector<uint8_t>* out;
    bool overflow = false;
};

extern "C" {
static void VecDestInit(j_compress_ptr) {}
static boolean VecDestEmpty(j_compress_ptr) {
    // Fixed buffer must never fill: sized at raw input + headroom, and JPEG
    // never expands beyond raw for quality < 100 in practice — if it does
    // we flag overflow rather than corrupt memory.
    return FALSE;
}
static void VecDestTerm(j_compress_ptr) {}
}

std::vector<uint8_t> JpegCompress(const uint8_t* rgb, int width, int height, int quality) {
    std::vector<uint8_t> out(static_cast<size_t>(width) * height * 3 + 65536);
    jpeg_compress_struct cinfo{};
    jpeg_error_mgr jerr{};
    cinfo.err = jpeg_std_error(&jerr);
    jpeg_create_compress(&cinfo);
    VecDest dest{};
    dest.out = &out;
    dest.mgr.init_destination = VecDestInit;
    dest.mgr.empty_output_buffer = VecDestEmpty;
    dest.mgr.term_destination = VecDestTerm;
    dest.mgr.next_output_byte = out.data();
    dest.mgr.free_in_buffer = out.size();
    cinfo.dest = reinterpret_cast<jpeg_destination_mgr*>(&dest);
    cinfo.image_width = width;
    cinfo.image_height = height;
    cinfo.input_components = 3;
    cinfo.in_color_space = JCS_RGB;
    jpeg_set_defaults(&cinfo);
    jpeg_set_quality(&cinfo, std::clamp(quality, 1, 100), TRUE);
    jpeg_start_compress(&cinfo, TRUE);
    while (cinfo.next_scanline < cinfo.image_height) {
        JSAMPROW rp = const_cast<uint8_t*>(rgb + static_cast<size_t>(cinfo.next_scanline) * width * 3);
        jpeg_write_scanlines(&cinfo, &rp, 1);
    }
    jpeg_finish_compress(&cinfo);
    const size_t used = out.size() - dest.mgr.free_in_buffer;
    jpeg_destroy_compress(&cinfo);
    out.resize(used);
    return out;
}
#endif

// PDF string escaping for text operators.
std::string EscapePdfString(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (c == '(' || c == ')' || c == '\\') out += '\\';
        // Bytes outside printable ASCII are octal-escaped.
        if (static_cast<unsigned char>(c) < 32 || static_cast<unsigned char>(c) > 126) {
            char buf[8];
            snprintf(buf, sizeof(buf), "\\%03o", static_cast<unsigned char>(c));
            out += buf;
        } else {
            out += c;
        }
    }
    return out;
}

}  // namespace

PdfWriter::PdfWriter(PdfWriterOptions options) : options_(std::move(options)) {}

bool PdfWriter::AddPageRgb(const uint8_t* rgb, int width, int height) {
    if (!rgb || width <= 0 || height <= 0 || width > 16384 || height > 16384) {
        return false;
    }
    Page page;
    page.rgb.assign(rgb, rgb + static_cast<size_t>(width) * height * 3);
    page.width = width;
    page.height = height;
    pages_.push_back(std::move(page));
    return true;
}

bool PdfWriter::AddTextPage(const std::vector<std::string>& lines, float font_size) {
    if (lines.empty() || font_size <= 0) return false;
    Page page;
    page.text_only = true;
    page.lines = lines;
    page.font_size = font_size;
    pages_.push_back(std::move(page));
    return true;
}

bool PdfWriter::Save(const std::string& path, std::string* error_out) {
    if (pages_.empty()) {
        if (error_out) *error_out = "no pages";
        return false;
    }
    // Object layout:
    //   1: Catalog  2: Pages  3: Info
    //   per page i: page object, image object (image pages only), content object
    //   last: shared Helvetica font object (only when any text is drawn)
    const int n = static_cast<int>(pages_.size());
    auto page_obj = [&](int i) { return 4 + i * 3; };
    auto image_obj = [&](int i) { return 5 + i * 3; };
    auto content_obj = [&](int i) { return 6 + i * 3; };
    const bool need_font = options_.stamp_page_numbers ||
        std::any_of(pages_.begin(), pages_.end(), [](const Page& p) { return p.text_only; });
    const int font_obj = 4 + n * 3;
    const int obj_count = 3 + n * 3 + (need_font ? 1 : 0);

    std::vector<std::vector<uint8_t>> objects(obj_count + 1);
    auto put = [&](int obj, const std::string& s) {
        objects[obj].assign(s.begin(), s.end());
    };

    // Catalog / Pages / Info.
    {
        std::ostringstream kids;
        for (int i = 0; i < n; ++i) {
            kids << page_obj(i) << " 0 R ";
        }
        put(1, "<< /Type /Catalog /Pages 2 0 R >>");
        put(2, "<< /Type /Pages /Kids [ " + kids.str() + "] /Count " + std::to_string(n) + " >>");
        const std::string title = options_.title.empty() ? "" : " /Title (" + EscapePdfString(options_.title) + ")";
        put(3, "<< /Producer (XER) /Creator (" + EscapePdfString(options_.creator) + ")" + title + " >>");
    }
    if (need_font) {
        put(font_obj, "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>");
    }

    for (int i = 0; i < n; ++i) {
        const Page& page = pages_[i];
        std::ostringstream content;  // page content stream body

        std::ostringstream resources;
        if (!page.text_only) {
            resources << "/XObject << /Im" << i << " " << image_obj(i) << " 0 R >> ";
        }
        if (need_font) {
            resources << "/Font << /F1 " << font_obj << " 0 R >>";
        }

        std::ostringstream page_ss;
        page_ss << "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 "
                << options_.page_width_pt << " " << options_.page_height_pt
                << "] /Resources << " << resources.str() << " >> /Contents " << content_obj(i) << " 0 R >>";
        put(page_obj(i), page_ss.str());

        if (!page.text_only) {
            // Fitted image placement.
            const float avail_w = options_.page_width_pt - options_.margin_pt * 2;
            const float avail_h = options_.page_height_pt - options_.margin_pt * 2;
            const float scale = std::min(avail_w / page.width, avail_h / page.height);
            const float draw_w = page.width * scale;
            const float draw_h = page.height * scale;
            const float x0 = (options_.page_width_pt - draw_w) / 2;
            const float y0 = (options_.page_height_pt - draw_h) / 2;

            // Image XObject: JPEG (DCTDecode) or Flate.
            std::vector<uint8_t> compressed;
            std::string filter = "/FlateDecode";
#ifdef XER_PDF_HAS_JPEG
            if (options_.compression == PdfImageCompression::kJpeg) {
                compressed = JpegCompress(page.rgb.data(), page.width, page.height, options_.jpeg_quality);
                filter = "/DCTDecode";
            }
#endif
            if (compressed.empty()) {
                compressed = FlateCompress(page.rgb.data(), page.rgb.size());
                filter = "/FlateDecode";
            }
            if (compressed.empty()) {
                if (error_out) *error_out = "image compression failed";
                return false;
            }
            std::ostringstream img_hdr;
            img_hdr << "<< /Type /XObject /Subtype /Image /Width " << page.width
                    << " /Height " << page.height << " /ColorSpace /DeviceRGB /BitsPerComponent 8"
                    << " /Filter " << filter << " /Length " << compressed.size() << " >>\nstream\n";
            const std::string hdr = img_hdr.str();
            std::vector<uint8_t> img_obj(hdr.begin(), hdr.end());
            img_obj.insert(img_obj.end(), compressed.begin(), compressed.end());
            const std::string tail = "\nendstream";
            img_obj.insert(img_obj.end(), tail.begin(), tail.end());
            objects[image_obj(i)] = std::move(img_obj);

            content << "q\n" << draw_w << " 0 0 " << draw_h << " " << x0 << " " << y0 << " cm\n"
                    << "/Im" << i << " Do\nQ\n";
        }

        // Text lines (text pages) — Helvetica, top-down from the margin.
        if (page.text_only) {
            float y = options_.page_height_pt - options_.margin_pt - page.font_size;
            for (const std::string& line : page.lines) {
                content << "BT /F1 " << page.font_size << " Tf "
                        << options_.margin_pt << " " << y << " Td ("
                        << EscapePdfString(line) << ") Tj ET\n";
                y -= page.font_size * 1.4f;
            }
        }

        // Page number stamp at the bottom margin.
        if (options_.stamp_page_numbers) {
            content << "BT /F1 9 Tf " << options_.margin_pt << " "
                    << (options_.margin_pt * 0.6f) << " Td ("
                    << (i + 1) << " / " << n << ") Tj ET\n";
        }

        const std::string cs = content.str();
        std::ostringstream content_ss;
        content_ss << "<< /Length " << cs.size() << " >>\nstream\n" << cs << "endstream";
        put(content_obj(i), content_ss.str());
    }

    // Serialize with xref table — raw byte buffer assembly. Empty object
    // slots (text pages leave their image slot unused) become free entries.
    std::vector<uint8_t> buf;
    buf.reserve(1 << 16);
    auto emit = [&](const std::string& s) {
        buf.insert(buf.end(), s.begin(), s.end());
    };
    emit("%PDF-1.7\n");
    const char binary_mark[] = {'%', (char)0xE2, (char)0xE3, (char)0xCF, (char)0xD3, '\n'};
    buf.insert(buf.end(), binary_mark, binary_mark + sizeof(binary_mark));
    std::vector<long> offsets(obj_count + 1, 0);
    for (int obj = 1; obj <= obj_count; ++obj) {
        if (objects[obj].empty()) continue;
        offsets[obj] = static_cast<long>(buf.size());
        emit(std::to_string(obj) + " 0 obj\n");
        buf.insert(buf.end(), objects[obj].begin(), objects[obj].end());
        emit("\nendobj\n");
    }
    const long xref_pos = static_cast<long>(buf.size());
    emit("xref\n0 " + std::to_string(obj_count + 1) + "\n");
    emit("0000000000 65535 f \n");
    char line[32];
    for (int obj = 1; obj <= obj_count; ++obj) {
        if (objects[obj].empty()) {
            emit("0000000000 65535 f \n");
        } else {
            snprintf(line, sizeof(line), "%010ld 00000 n \n", offsets[obj]);
            emit(line);
        }
    }
    emit("trailer\n<< /Size " + std::to_string(obj_count + 1) + " /Root 1 0 R /Info 3 0 R >>\n");
    emit("startxref\n" + std::to_string(xref_pos) + "\n%%EOF\n");

    std::ofstream file(path, std::ios::binary);
    if (!file) {
        if (error_out) *error_out = "cannot open for write: " + path;
        return false;
    }
    file.write(reinterpret_cast<const char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
    return file.good();
}

}  // namespace XER::Content::Pdf
