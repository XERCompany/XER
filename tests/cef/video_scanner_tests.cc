// VideoScanner contract tests: BGRA frames in, structured scan-to-text
// results out. QR fixtures are synthesized through the MVE encoder —
// the same encode/render/decode pipeline the mve suite round-trips.
#include "../../src/cef/cef_media.h"
#include "../../src/content/mve/mve_qr_encode.h"
#include "../../src/content/mve/mve_datamatrix_encode.h"
#include "../../src/content/mve/mve_datamatrix.h"
#include "../../src/content/mve/mve_image.h"

#include <cstdio>
#include <string>
#include <vector>
#include <algorithm>

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { \
    std::printf("FAIL %d: %s\n", __LINE__, #cond); ++failures; } } while (0)

namespace {

// Expand a grayscale image into a BGRA frame of the same size.
std::vector<uint8_t> ToBgra(const XER::MVE::GrayImage& gray) {
    std::vector<uint8_t> bgra(static_cast<size_t>(gray.width) * gray.height * 4);
    for (size_t i = 0; i < static_cast<size_t>(gray.width) * gray.height; ++i) {
        bgra[i * 4 + 0] = gray.pixels[i];
        bgra[i * 4 + 1] = gray.pixels[i];
        bgra[i * 4 + 2] = gray.pixels[i];
        bgra[i * 4 + 3] = 255;
    }
    return bgra;
}

XER::MVE::GrayImage MakeQr(const std::string& text, int scale = 6) {
    std::vector<uint8_t> modules;
    int dimension = 0;
    if (!XER::MVE::EncodeQr(text, {}, &modules, &dimension)) return {};
    return XER::MVE::RenderQrImage(modules, dimension, scale);
}

// Render a data matrix module grid into a gray image (quiet zone + scale).
XER::MVE::GrayImage MakeDm(const std::string& text, int scale = 5) {
    std::vector<uint8_t> modules;
    int dim = 0;
    if (!XER::MVE::EncodeDataMatrix(text, &modules, &dim)) return {};
    const int quiet = 2, total = dim + quiet * 2;
    XER::MVE::GrayImage img(total * scale, total * scale);
    std::fill(img.pixels.begin(), img.pixels.end(), 255);
    for (int y = 0; y < dim; ++y) {
        for (int x = 0; x < dim; ++x) {
            if (!modules[static_cast<size_t>(y) * dim + x]) continue;
            for (int dy = 0; dy < scale; ++dy) {
                for (int dx = 0; dx < scale; ++dx) {
                    img.pixels[static_cast<size_t>((y + quiet) * scale + dy) * img.width +
                               (x + quiet) * scale + dx] = 0;
                }
            }
        }
    }
    return img;
}

}  // namespace

int main() {
    // Detection edge: a QR appearing in video is announced with its payload.
    {
        std::vector<XER::Cef::ScannedCode> hits;
        XER::Cef::VideoScanner scanner([&](const XER::Cef::ScannedCode& c) { hits.push_back(c); });
        const auto gray = MakeQr("https://xer.example/scan");
        CHECK(gray.Valid());
        const auto bgra = ToBgra(gray);
        scanner.PushFrame(bgra.data(), gray.width, gray.height);
        CHECK(hits.size() == 1);
        CHECK(hits[0].text == "https://xer.example/scan");
        CHECK(hits[0].format == "QR");
        CHECK(scanner.FramesScanned() == 1);
    }

    // Dedup: the same payload across consecutive frames fires exactly once.
    {
        int calls = 0;
        XER::Cef::VideoScanner scanner([&](const XER::Cef::ScannedCode&) { ++calls; });
        const auto gray = MakeQr("repeat-me");
        const auto bgra = ToBgra(gray);
        for (int i = 0; i < 10; ++i) scanner.PushFrame(bgra.data(), gray.width, gray.height);
        CHECK(calls == 1);
    }

    // Toggle contract: disabled drops frames entirely — no scanning cost.
    {
        int calls = 0;
        XER::Cef::VideoScanner scanner([&](const XER::Cef::ScannedCode&) { ++calls; });
        const auto gray = MakeQr("hidden");
        const auto bgra = ToBgra(gray);
        scanner.SetEnabled(false);
        scanner.PushFrame(bgra.data(), gray.width, gray.height);
        CHECK(calls == 0);
        CHECK(scanner.FramesScanned() == 0);
        CHECK(scanner.FramesDropped() == 1);
        scanner.SetEnabled(true);
        scanner.PushFrame(bgra.data(), gray.width, gray.height);
        CHECK(calls == 1);  // re-enabled detects anew
    }

    // Distinct payloads in one frame each report independently.
    {
        std::vector<std::string> texts;
        XER::Cef::VideoScanner scanner([&](const XER::Cef::ScannedCode& c) { texts.push_back(c.text); });
        const auto a = MakeQr("first");
        const auto bgra_a = ToBgra(a);
        scanner.PushFrame(bgra_a.data(), a.width, a.height);
        const auto b = MakeQr("second");
        const auto bgra_b = ToBgra(b);
        scanner.PushFrame(bgra_b.data(), b.width, b.height);
        CHECK(texts.size() == 2);
        CHECK(texts[0] == "first");
        CHECK(texts[1] == "second");
    }

    // Data matrix in video: screen-rendered symbol reports as DataMatrix.
    {
        std::vector<XER::Cef::ScannedCode> hits;
        XER::Cef::VideoScanner scanner([&](const XER::Cef::ScannedCode& c) { hits.push_back(c); });
        const auto gray = MakeDm("dm-in-video");
        CHECK(gray.Valid());
        const auto bgra = ToBgra(gray);
        scanner.PushFrame(bgra.data(), gray.width, gray.height);
        
        CHECK(hits.size() == 1);
        if (!hits.empty()) {
            CHECK(hits[0].text == "dm-in-video");
            CHECK(hits[0].format == "DataMatrix");
        }
    }

    // Blank frames detect nothing and report no false positives.
    {
        int calls = 0;
        XER::Cef::VideoScanner scanner([&](const XER::Cef::ScannedCode&) { ++calls; });
        std::vector<uint8_t> blank(320 * 240 * 4, 128);
        scanner.PushFrame(blank.data(), 320, 240);
        CHECK(calls == 0);
        CHECK(scanner.Visible().empty());
    }

    if (failures) {
        std::printf("video_scanner_tests: %d FAILURES\n", failures);
        return 1;
    }
    std::printf("video_scanner_tests: all green\n");
    return 0;
}
