#include "mve_engine.h"

#include <array>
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
    return 0;
}
