#include "mve_engine.h"
#include "mve_preprocess.h"
#include "mve_qr_encode.h"
#include "image/core/image_buffer.h"

#include <algorithm>
#include <cstdlib>
#include <iostream>

using namespace XER::MVE;

#define CHECK(expr) do { if (!(expr)) { \
    std::cerr << "MVE check failed at line " << __LINE__ << ": " #expr << '\n'; \
    std::exit(1); \
} } while (false)

static void TestQr() {
    std::vector<uint8_t> modules;
    int dimension = 0;
    CHECK(!EncodeQr(std::string(30, 'x'), {1, 1}, &modules, &dimension));
    CHECK(!DecodeQrGrid({}, 21).valid);
    for (int version = 1; version <= 40; ++version) {
        CHECK(EncodeQr("XER", {1, version}, &modules, &dimension));
        CHECK(DecodeQrGrid(modules, dimension).text == "XER");
    }
    CHECK(EncodeQr("XER", {}, &modules, &dimension));
    for (int scale : {1, 2, 3, 4, 8, 10}) {
        auto image = RenderQrImage(modules, dimension, scale);
        CHECK(DecodeQr(image).text == "XER");
        for (auto& p : image.pixels) p = 255 - p;
        auto inverted = DecodeQr(image);
        CHECK(inverted.inverted && inverted.text == "XER");
    }
}

static void TestCapture() {
    image::ImageBuffer buffer(320, 240, image::PixelFormat::Gray8);
    for (int y = 32; y < 200; ++y) std::fill_n(buffer.Data() + y * 320 + 48, 227, 240);
    const auto image = FromImageBuffer(buffer);
    VisionEngine engine;
    auto photo = engine.AnalyzePhoto(image);
    CHECK(photo.document.valid && photo.quality.Usable());
    CHECK(!photo.ocr_enabled && !photo.objects_enabled && !photo.faces_enabled);
    CHECK(PrepareDocument(image, photo.document, DocumentMode::Binary).Valid());
    for (int i = 1; i <= 6; ++i) CHECK(engine.ProcessFrame(image).capture.capture == (i == 4));
    engine.ResetTracking();
    CHECK(engine.ProcessFrame(image).capture.stable_frames == 1);
    CHECK(!engine.ProcessFrame({}).valid);
}

int main() {
    TestQr();
    TestCapture();
}
