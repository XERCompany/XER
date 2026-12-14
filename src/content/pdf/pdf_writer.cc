#include "pdf_writer.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>

// Flate compression: zlib is a required dependency of the content layer.
#include <zlib.h>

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

bool PdfWriter::Save(const std::string& path, std::string* error_out) {
    if (pages_.empty()) {
        if (error_out) *error_out = "no pages";
        return false;
    }
    // Object layout:
    //   1: Catalog  2: Pages  3: Info
    //   per page i: page object, image object, content object
    const int n = static_cast<int>(pages_.size());
    auto page_obj = [&](int i) { return 4 + i * 3; };
    auto image_obj = [&](int i) { return 5 + i * 3; };
    auto content_obj = [&](int i) { return 6 + i * 3; };
    const int obj_count = 3 + n * 3;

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
        const std::string title = options_.title.empty() ? "" : " /Title (" + options_.title + ")";
        put(3, "<< /Producer (XER) /Creator (" + options_.creator + ")" + title + " >>");
    }

    // Pages with fitted image placement.
    for (int i = 0; i < n; ++i) {
        const Page& page = pages_[i];
        const float avail_w = options_.page_width_pt - options_.margin_pt * 2;
        const float avail_h = options_.page_height_pt - options_.margin_pt * 2;
        const float scale = std::min(avail_w / page.width, avail_h / page.height);
        const float draw_w = page.width * scale;
        const float draw_h = page.height * scale;
        const float x0 = (options_.page_width_pt - draw_w) / 2;
        const float y0 = (options_.page_height_pt - draw_h) / 2;

        std::ostringstream page_ss;
        page_ss << "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 "
                << options_.page_width_pt << " " << options_.page_height_pt
                << "] /Resources << /XObject << /Im" << i << " " << image_obj(i)
                << " 0 R >> >> /Contents " << content_obj(i) << " 0 R >>";
        put(page_obj(i), page_ss.str());

        // Image XObject: Flate-compressed RGB24.
        const std::vector<uint8_t> compressed = FlateCompress(page.rgb.data(), page.rgb.size());
        if (compressed.empty()) {
            if (error_out) *error_out = "flate compression failed";
            return false;
        }
        std::ostringstream img_hdr;
        img_hdr << "<< /Type /XObject /Subtype /Image /Width " << page.width
                << " /Height " << page.height << " /ColorSpace /DeviceRGB /BitsPerComponent 8"
                << " /Filter /FlateDecode /Length " << compressed.size() << " >>\nstream\n";
        // Hoist: .str() on the same stream twice yields two distinct temporaries.
        const std::string hdr = img_hdr.str();
        std::vector<uint8_t> img_obj(hdr.begin(), hdr.end());
        img_obj.insert(img_obj.end(), compressed.begin(), compressed.end());
        const std::string tail = "\nendstream";
        img_obj.insert(img_obj.end(), tail.begin(), tail.end());
        objects[image_obj(i)] = std::move(img_obj);

        // Content stream: cm matrix places the image.
        std::ostringstream content;
        content << "q\n" << draw_w << " 0 0 " << draw_h << " " << x0 << " " << y0 << " cm\n"
                << "/Im" << i << " Do\nQ\n";
        const std::string cs = content.str();
        std::ostringstream content_ss;
        content_ss << "<< /Length " << cs.size() << " >>\nstream\n" << cs << "endstream";
        put(content_obj(i), content_ss.str());
    }

    // Serialize with xref table — raw byte buffer assembly.
    std::vector<uint8_t> buf;
    buf.reserve(1 << 16);
    auto emit = [&](const std::string& s) {
        buf.insert(buf.end(), s.begin(), s.end());
    };
    auto emit_bytes = [&](const std::vector<uint8_t>& v) {
        buf.insert(buf.end(), v.begin(), v.end());
    };
    emit("%PDF-1.7\n");
    const char binary_mark[] = {'%', (char)0xE2, (char)0xE3, (char)0xCF, (char)0xD3, '\n'};
    buf.insert(buf.end(), binary_mark, binary_mark + sizeof(binary_mark));
    std::vector<long> offsets(obj_count + 1, 0);
    for (int obj = 1; obj <= obj_count; ++obj) {
        offsets[obj] = static_cast<long>(buf.size());
        emit(std::to_string(obj) + " 0 obj\n");
        emit_bytes(objects[obj]);
        emit("\nendobj\n");
    }
    const long xref_pos = static_cast<long>(buf.size());
    emit("xref\n0 " + std::to_string(obj_count + 1) + "\n");
    emit("0000000000 65535 f \n");
    char line[32];
    for (int obj = 1; obj <= obj_count; ++obj) {
        snprintf(line, sizeof(line), "%010ld 00000 n \n", offsets[obj]);
        emit(line);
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
