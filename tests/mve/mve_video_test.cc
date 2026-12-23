#include "mve_engine.h"
#include "mve_qr_encode.h"
#include "content/video/video_frame.h"
#include "image/core/image_buffer.h"
#include "media/decoders/decoder.h"
#include "video/frame_source.h"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <utility>

using namespace XER::MVE;

#define CHECK(expr) do { if (!(expr)) { \
    std::cerr << "MVE video check failed at line " << __LINE__ << ": " #expr << '\n'; \
    std::exit(1); \
} } while (false)

static void TestPixels() {
    using enum XER::Media::PixelFormat;
    const uint8_t yuy2[] = {16, 128, 235, 128};
    CHECK(FromVideoPixels(yuy2, 2, 1, kYUY2).pixels ==
          std::vector<uint8_t>({0, 0, 0, 255, 255, 255, 255, 255}));
    CHECK(!FromVideoPixels(yuy2, 1, 1, kUnknown).Valid());
    CHECK(!FromVideoPixels(yuy2, 1, 2, kYUY2).Valid());
    CHECK(!FromVideoPixels(yuy2, 2, 1, kRGBA).Valid());

    VisionEngine engine;
    XER::Media::DecodedFrame decoded;
    decoded.width = 2;
    decoded.height = 1;
    decoded.pixels = {30, 20, 10, 40, 90, 80, 70, 60};
    auto result = engine.ProcessVideoFrame(decoded);
    CHECK(result.valid && !result.pts_us && !result.source_sequence);
    CHECK(result.image.pixels == std::vector<uint8_t>({10, 20, 30, 40, 70, 80, 90, 60}));
    video::Frame packed;
    CHECK(packed.Adopt(2, 1, video::PixelFormat::BGRA8, std::vector<uint8_t>(decoded.pixels)));
    packed.SetPts(XER::Media::kNoTimestamp);
    const auto bgra = engine.ProcessVideoFrame(packed);
    CHECK(bgra.valid && !bgra.pts_us && bgra.image.pixels == result.image.pixels);
    CHECK(!FromVideoPixels(decoded.pixels, 1, 1, kBGRA).Valid());
    image::ImageBuffer target(2, 1, image::PixelFormat::BGRA8);
    CHECK(CopyToImageBuffer(result.image, target));
    CHECK(std::equal(decoded.pixels.begin(), decoded.pixels.end(), target.Data()));
    CHECK(FromImageBuffer(target).pixels == result.image.pixels);
    image::ImageBuffer wrong(1, 2);
    CHECK(!CopyToImageBuffer(result.image, wrong));
    CHECK(wrong.Data()[0] == 0);
    image::ImageBuffer gray(2, 1, image::PixelFormat::Gray8);
    CHECK(!CopyToImageBuffer(result.image, gray));
    decoded.timestamp = 0;
    CHECK(engine.ProcessVideoFrame(decoded).pts_us == 0);
    decoded.channels = 2;
    CHECK(!engine.ProcessVideoFrame(decoded).valid);
    decoded.channels = 0;
    decoded.pixels.pop_back();
    CHECK(!engine.ProcessVideoFrame(decoded).valid);

    // The two chroma blocks are red and white. Interleaved and planar data
    // must produce the same colors across both rows.
    video::Frame nv12, i420;
    CHECK(nv12.Adopt(4, 2, video::PixelFormat::NV12,
                     {81, 81, 235, 235, 81, 81, 235, 235, 90, 240, 128, 128}));
    CHECK(i420.Adopt(4, 2, video::PixelFormat::YUV420P,
                     {81, 81, 235, 235, 81, 81, 235, 235, 90, 128, 240, 128}));
    auto color = engine.ProcessVideoFrame(nv12).image;
    CHECK(color.Valid() && color.pixels == engine.ProcessVideoFrame(i420).image.pixels);
    CHECK(color.Pixel(0, 0)[0] >= 254 && color.Pixel(0, 0)[2] == 0);
    CHECK(color.Pixel(3, 1)[2] == 255 && color.Pixel(3, 1)[0] == 255);
    CHECK(color.Pixel(1, 1)[3] == 255);
    i420.Meta().width = 6;
    CHECK(!engine.ProcessVideoFrame(i420).valid);
    CHECK(!engine.ProcessVideoFrame(video::Frame(3, 2, video::PixelFormat::NV12)).valid);
    nv12.Meta().width = nv12.Meta().height = std::numeric_limits<int>::max();
    CHECK(!engine.ProcessVideoFrame(nv12).valid);
}

class SingleFrameSource final : public video::FrameSource {
public:
    bool Open(const std::string&) override { open = true; return true; }
    void Close() override { open = false; }
    bool IsOpen() const override { return open; }
    std::shared_ptr<video::Frame> NextFrame() override { return std::exchange(next, nullptr); }
    int Width() const override { return next ? next->Width() : 0; }
    int Height() const override { return next ? next->Height() : 0; }
    double Fps() const override { return 25; }
    bool open = false;
    std::shared_ptr<video::Frame> next;
};

static void TestSource() {
    std::vector<uint8_t> modules;
    int dim = 0;
    CHECK(EncodeQr("XER video", {}, &modules, &dim));
    const auto qr = RenderQrImage(modules, dim, 4);
    auto input = std::make_shared<video::Frame>(qr.width, qr.height, video::PixelFormat::RGBA8);
    for (size_t i = 0; i < qr.pixels.size(); ++i) {
        std::fill_n(input->Data() + i * 4, 3, qr.pixels[i]);
        input->Data()[i * 4 + 3] = 255;
    }
    input->SetPts(40000);
    SingleFrameSource source;
    source.next = input;
    VisionEngine engine;
    CHECK(!engine.PumpVideo(source).valid && source.next);
    CHECK(source.Open("test"));
    LiveOptions options;
    options.analysis.qr_limit = 1;
    auto frame = engine.PumpVideo(source, options);
    CHECK(frame.valid && frame.pts_us == 40000);
    CHECK(frame.qr_codes.size() == 1 && frame.qr_codes.front().text == "XER video");
    engine.DrawOverlays(frame);
    image::ImageBuffer preview(qr.width, qr.height);
    CHECK(CopyToImageBuffer(frame.image, preview));
    CHECK(!std::equal(frame.image.pixels.begin(), frame.image.pixels.end(), input->Data()));
    CHECK(std::equal(frame.image.pixels.begin(), frame.image.pixels.end(), preview.Data()));
    CHECK(!engine.PumpVideo(source).valid && source.IsOpen());
}

static void TestTimeline() {
    XER::Content::Video::VideoFrame video;
    video.width = 320;
    video.height = 240;
    video.bgra.resize(320 * 240 * 4);
    for (int y = 32; y < 200; ++y) std::fill_n(video.bgra.data() + (y * 320 + 48) * 4, 227 * 4, 240);
    VisionEngine engine;
    video.position_seconds = 2.5;
    video.sequence = 10;
    auto frame = engine.ProcessVideoFrame(video);
    CHECK(frame.pts_us == 2500000 && frame.source_sequence == 10 && frame.capture.stable_frames == 1);
    ++video.sequence;
    CHECK(engine.ProcessVideoFrame(video).capture.stable_frames == 2);
    video.position_seconds = 0.25;
    ++video.sequence;
    CHECK(engine.ProcessVideoFrame(video).capture.stable_frames == 1);
    video.position_seconds = -1;
    ++video.sequence;
    frame = engine.ProcessVideoFrame(video);
    CHECK(!frame.pts_us && frame.capture.stable_frames == 2);
    video.position_seconds = 0.125;
    ++video.sequence;
    CHECK(engine.ProcessVideoFrame(video).capture.stable_frames == 1);
    CHECK(!engine.ProcessVideoFrame(video).valid);
    ++video.sequence;
    CHECK(engine.ProcessVideoFrame(video).capture.stable_frames == 2);
    CHECK(!engine.ProcessVideoFrame(video).valid);
    ++video.sequence;
    CHECK(engine.ProcessVideoFrame(video).capture.stable_frames == 3);
    video.sequence = 1;
    CHECK(engine.ProcessVideoFrame(video).capture.stable_frames == 1);
    video.position_seconds = std::numeric_limits<double>::infinity();
    ++video.sequence;
    CHECK(!engine.ProcessVideoFrame(video).pts_us);
    video.bgra.pop_back();
    CHECK(!engine.ProcessVideoFrame(video).valid);
    video.bgra.push_back(0);
    ++video.sequence;
    CHECK(engine.ProcessVideoFrame(video).capture.stable_frames == 1);

    ++video.height;
    video.bgra.resize(video.width * video.height * 4);
    ++video.sequence;
    CHECK(engine.ProcessVideoFrame(video).capture.stable_frames == 1);
    SingleFrameSource empty;
    CHECK(empty.Open("empty") && !engine.PumpVideo(empty).valid);
    ++video.sequence;
    CHECK(engine.ProcessVideoFrame(video).capture.stable_frames == 1);
    engine.ResetTracking();
    ++video.sequence;
    CHECK(engine.ProcessVideoFrame(video).capture.stable_frames == 1);
}

int main() {
    TestPixels();
    TestSource();
    TestTimeline();
}
