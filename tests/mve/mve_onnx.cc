#include "mve_engine.h"

#include <array>
#include <cmath>
#include <limits>
#include <iostream>
#include <string_view>

using namespace XER::MVE;

#define CHECK(expr) do { if (!(expr)) { \
    std::cerr << "MVE ONNX test failed at " << __LINE__ << ": " #expr << " " << error << '\n'; \
    return 1; \
} } while (false)

int main(int argc, char** argv) {
    std::string error;
    XER::AI::Onnx::Session session;
    const std::array<float, 12> values = {-1, 2, 3, -4};
    const XER::AI::Onnx::Input input{"", {1, 3, 2, 2}, values.data()};
    std::vector<XER::AI::Onnx::TensorView> out;
    for (const auto ep : {InferenceProvider::Cpu, InferenceProvider::Auto,
                          InferenceProvider::Cuda, InferenceProvider::DirectML}) {
        CHECK(session.LoadWithOptions("relu.onnx", {ep}, &error));
        CHECK(error.empty() && session.IsLoaded());
        CHECK(session.Run({input}, &out, &error));
        CHECK(out.size() == 1 && out[0].ElementCount() == 12 && out[0].data[0] == 0 && out[0].data[1] == 2);
        const auto report = session.Providers();
        CHECK(!report.selected.empty());
        if (ep == InferenceProvider::Cpu) CHECK(report.selected == "CPU" && report.failures.empty());
        if (ep != InferenceProvider::Cpu && report.selected == "CPU") CHECK(!report.failures.empty());
        std::cout << "ORT primary provider " << report.selected << '\n';
        for (const auto& failure : report.failures) std::cout << "  " << failure << '\n';
    }
    for (const auto ep : {InferenceProvider::Cuda, InferenceProvider::DirectML}) {
        CHECK(!session.LoadWithOptions("relu.onnx", {ep, 999999, false}, &error));
        CHECK(!session.IsLoaded() && !error.empty() && session.Providers().selected.empty());
        CHECK(session.Providers().failures.size() == 1);
    }
    CHECK(!session.LoadWithOptions("relu.onnx", {InferenceProvider::Auto, -1}, &error));
    CHECK(!error.empty());
    CHECK(session.Load("relu.onnx", "onnxruntime", &error));
    CHECK(session.Run({input}, &out, &error) && error.empty());

    // An explicitly requested CI device must run this graph without CPU fallback.
    if (argc > 1) {
        const std::string_view name(argv[1]);
        CHECK(name == "CUDA" || name == "DirectML");
        const auto ep = name == "CUDA" ? InferenceProvider::Cuda : InferenceProvider::DirectML;
        CHECK(session.LoadWithOptions("relu.onnx", {ep, 0, false}, &error));
        CHECK(session.Providers().selected == name && session.Providers().failures.empty());
        CHECK(session.Run({input}, &out, &error));
        CHECK(out[0].data[0] == 0 && out[0].data[1] == 2);
    }

    VisionEngine engine({InferenceProvider::Cpu});
    CHECK(engine.LoadObjectDetector("objects.onnx", &error));
    CHECK(engine.LoadOcr("det.onnx", "rec.onnx", "dictionary.txt", &error));
    CHECK(engine.Providers().objects.selected == "CPU");
    CHECK(engine.Providers().text_detector.selected == "CPU");
    CHECK(engine.Providers().text_recognizer.selected == "CPU");
    CHECK(!engine.LoadOcr("det.onnx", "missing.onnx", "dictionary.txt", &error));
    const RgbaImage image(240, 120);
    auto photo = engine.AnalyzePhoto(image);
    error = photo.ocr.error + " lines=" + std::to_string(photo.ocr.lines.size());
    CHECK(photo.objects_enabled && photo.objects.size() == 1);
    CHECK(photo.ocr_enabled && photo.ocr.error.empty() && photo.ocr.lines.size() == 1);
    CHECK(photo.ocr.lines[0].text == "\xd0\xaf A");
    CHECK(photo.ocr.lines[0].confidence == 1.0f);
    CHECK(engine.LoadOcr("irregular.onnx", "rec.onnx", "dictionary.txt", &error));
    auto read = engine.ReadText(image);
    CHECK(read.error.empty() && read.lines.size() == 1);
    CHECK(read.Layout().text == photo.ocr.lines[0].text);
    CHECK(read.lines[0].corners[2][1] - read.lines[0].corners[0][1] > 70);
    CHECK(photo.objects[0].track_id == 0);
    auto first = engine.ProcessFrame(image);
    auto second = engine.ProcessFrame(image);
    CHECK(first.objects.size() == 1 && second.objects.size() == 1);
    CHECK(first.objects[0].track_id && first.objects[0].track_id == second.objects[0].track_id);
    CHECK(second.objects[0].track_hits == 2);
    LiveOptions live;
    live.track_objects = false;
    auto disabled = engine.ProcessFrame(image, live);
    CHECK(disabled.objects.size() == 1 && disabled.objects[0].track_id == 0);
    auto restarted = engine.ProcessFrame(image);
    CHECK(restarted.objects.size() == 1 && restarted.objects[0].track_hits == 1);

    CHECK(engine.LoadObjectDetector("end_to_end.onnx", &error));
    auto detections = engine.DetectObjects(image, &error);
    CHECK(error.empty() && detections.size() == 1 && detections[0].label == "dog");
    CHECK(std::abs(detections[0].x0 - 60) < 0.001f && std::abs(detections[0].y0 - 7.5f) < 0.001f);
    CHECK(engine.LoadObjectDetector("no_objects.onnx", &error));
    CHECK(engine.DetectObjects(image, &error).empty() && error.empty());
    CHECK(session.LoadWithOptions("no_objects.onnx", {InferenceProvider::Cpu}, &error));
    const std::array<float, 3 * 32 * 32> blank{};
    CHECK(session.Run({{"", {1, 3, 32, 32}, blank.data()}}, &out, &error));
    CHECK(out.size() == 1 && out[0].ElementCount() == 0 && !out[0].data);

    RgbaImage texture(9, 7);
    for (size_t i = 0; i < texture.pixels.size(); ++i) texture.pixels[i] = static_cast<uint8_t>(i);
    auto model = engine.OpenImageModel("tile.onnx", {}, &error);
    CHECK(model && model->Providers().selected == "CPU");
    CHECK(model->Enhance(texture, &error, 6, 1).pixels == texture.pixels && error.empty());
    CHECK(!model->Enhance(texture, &error, 6, 3).Valid() && !error.empty());
    CHECK(!model->Enhance({}, &error).Valid());
    ImageModelOptions opts;
    opts.output = "missing";
    CHECK(!engine.OpenImageModel("tile.onnx", opts, &error) && !error.empty());
    opts.output = "Y";
    opts.stddev[1] = 0;
    CHECK(!engine.OpenImageModel("tile.onnx", opts, &error));
    opts.stddev[1] = 2;
    model = engine.OpenImageModel("tile.onnx", opts, &error);
    CHECK(model);
    auto normalized = model->Enhance(texture, &error, 6, 1);
    CHECK(normalized.Valid() && normalized.Pixel(1, 0)[1] == 3);
    model = engine.OpenImageModel("double.onnx", {}, &error);
    CHECK(model);
    auto upscaled = model->Enhance(texture, &error, 2, 0);
    CHECK(upscaled.width == 18 && upscaled.height == 14 && upscaled.Valid());
    CHECK(upscaled.Pixel(17, 13)[0] == 255 && upscaled.Pixel(17, 13)[2] == 0);
    CHECK(upscaled.Pixel(17, 13)[3] == texture.Pixel(8, 6)[3]);

    model = engine.OpenImageModel("seg.onnx", {}, &error);
    CHECK(model);
    auto classes = model->Segment(image, &error);
    CHECK(classes.Valid() && classes.width == 240 && classes.height == 120);
    CHECK(classes.At(119, 0) == 0 && classes.At(120, 119) == 1);
    CHECK(!model->Depth(image, &error).Valid() && !error.empty());
    model = engine.OpenImageModel("depth.onnx", {}, &error);
    CHECK(model);
    auto depth = model->Depth(texture, &error);
    CHECK(depth.Valid() && depth.width == 2 && depth.height == 1 && depth.At(1, 0) == 0.75f);
    auto mask = model->Segment(image, &error);
    CHECK(mask.Valid() && mask.At(119, 0) == 0 && mask.At(120, 0) == 255);
    CHECK(model->Embed(image, &error).empty() && !error.empty());

    model = engine.OpenImageModel("vector.onnx", {}, &error);
    CHECK(model);
    auto query = model->Embed(image, &error);
    CHECK(query.size() == 3 && query[0] == 0.6f && query[1] == 0.8f);
    std::vector<std::vector<float>> gallery{{0, 0, 0}, {1}, {0, 1, 0}, {3, 4, 0},
                                            {std::numeric_limits<float>::infinity(), 0, 0}, {0, -1, 0}};
    auto matches = SearchImages(query, gallery, 2);
    CHECK(matches.size() == 2 && matches[0].index == 3 && matches[1].index == 2);
    CHECK(std::abs(matches[0].similarity - 1.f) < 1e-6f && matches[1].similarity == 0.8f);
    CHECK(SearchImages(query, gallery).size() == 3 && SearchImages({}, gallery).empty());
    return 0;
}
