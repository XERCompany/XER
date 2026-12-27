// Headless check of the Audio Editor workspace: pointer selection,
// clipboard, an effect through the worker, undo, preview isolation and a
// save/open round trip, all through a real WidgetTree.
#include <cmath>
#include <filesystem>
#include <string>

#include "audio_workspace.h"
#include "helper/path_utils.h"
#include "rendering/windows/software_renderer.h"
#include "ve_theme.h"
#include "widgets/widget_tree.h"

namespace XER::VideoEditor::Ui2 {

std::string Ui2AudioWorkspaceSmoke() {
    namespace W = XER::UI::Widgets;
    namespace AE = XER::VideoEditor::AudioEdit;
    namespace Path = XER::Helper::Path;
    std::string status;
    bool failed = false;
    AudioWorkspace::Hooks hooks;
    hooks.on_status = [&](const std::string& s, bool e) {
        status = s;
        failed = e;
    };
    auto ws = AudioWorkspace::Create(std::move(hooks));
    W::WidgetTree tree;
    tree.SetRoot(ws);
    const auto tokens = Theme::DarkTokens();
    const XER::UI::Layout::Rect frame{0.0f, 0.0f, 1200.0f, 700.0f};
    tree.Layout(frame, tokens);

    ws->Paste();
    if (!failed) return "pasting an empty clipboard should report an error";
    ws->NewDocument(AE::GenerateTone(48000, 2, 4.0, AE::Waveform::Sine,
                                     440.0, -20.0),
                    "tone");
    tree.Layout(frame, tokens);

    // Drag across the middle half of the lanes.
    const auto b = ws->Wave()->GetBounds();
    const auto mouse = [&](W::Event::Type type, float fx) {
        W::Event e{};
        e.type = type;
        e.mouse_button = W::MouseButton::Left;
        e.position = {b.x + b.width * fx, b.y + b.height * 0.6f};
        tree.HandleEvent(e);
    };
    mouse(W::Event::Type::MouseDown, 0.25f);
    mouse(W::Event::Type::MouseMove, 0.5f);
    mouse(W::Event::Type::MouseMove, 0.75f);
    mouse(W::Event::Type::MouseUp, 0.75f);
    const AE::Range sel = ws->Wave()->Selection();
    if (std::abs(static_cast<double>(sel.Length()) - 96000.0) > 1000.0) {
        return "drag selected " + std::to_string(sel.Length()) + " frames";
    }

    ws->Cut();
    if (ws->Doc()->Frames() != 192000 - sel.Length()) return "cut length";
    ws->Paste();
    if (ws->Doc()->Frames() != 192000) return "paste length";
    ws->Undo();
    ws->Undo();
    if (ws->Doc()->Frames() != 192000 || ws->Doc()->CanUndo()) {
        return "undo did not return to the original";
    }

    ws->SelectAll();
    ws->RunOp("gain", {6.0f});
    if (!ws->Busy()) return "the effect should run on the worker";
    ws->FlushJobs();
    if (std::abs(AE::Measure(ws->Doc()->Data()).sample_peak_db + 14.0) >
        0.1) {
        return "gain was not applied: " + status;
    }
    const std::uint64_t revision = ws->Doc()->Revision();
    ws->PreviewOp("reverse", {});
    ws->FlushJobs();
    ws->StopTransport();
    if (ws->Doc()->Revision() != revision) return "preview edited the file";
    ws->RunOp("denoise", {85.0f, 18.0f});
    ws->FlushJobs();
    if (!failed || ws->Doc()->Revision() != revision) {
        return "noise reduction without a profile should fail cleanly";
    }

    const auto dir = std::filesystem::temp_directory_path() /
                     "xer_audio_workspace_smoke";
    const std::string path = Path::ToUtf8(dir / "round trip.flac");
    ws->SaveTo(path, *AE::FormatForPath(path), 0);
    ws->FlushJobs();
    if (failed || ws->IsDirty()) return "save failed: " + status;
    ws->OpenPath(path, "", 1.0, 2.0);
    ws->FlushJobs();
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    if (failed || ws->Doc()->Frames() != 192000) {
        return "open failed: " + status;
    }
    if (ws->Wave()->Selection().Length() != 48000) {
        return "the clip span was not selected";
    }

#if defined(_WIN32)
    XER::UI::Rendering::Windows::SoftwareRenderer renderer(nullptr);
    for (const unsigned dpi : {96u, 144u, 192u}) {
        renderer.SetDpi(dpi);
        tree.Layout(frame, tokens);
        const auto bounds = ws->Wave()->GetBounds();
        if (bounds.width <= 0 || bounds.height <= 0) return "empty waveform bounds";
        for (const float fraction : {0.25f, 0.75f}) {
            const float dip = bounds.x + bounds.width * fraction;
            const float pixel = std::round(dip * dpi / 96.0f);
            const float mapped = pixel * 96.0f / dpi;
            if (std::abs(mapped - dip) > 0.51f || mapped < bounds.x ||
                mapped > bounds.x + bounds.width) return "DPI waveform hit mismatch";
        }
        tree.Render(renderer, tokens, nullptr);
        if (!renderer.Pixels()) return "empty scaled render";
    }
    renderer.SetDpi(96);
    for (const auto view : {AudioWaveSurface::View::Waveform,
                            AudioWaveSurface::View::Both}) {
        ws->Wave()->SetView(view);
        tree.Layout(frame, tokens);
        tree.Render(renderer, tokens, nullptr);
    }
    const std::uint32_t* px = renderer.Pixels();
    if (px == nullptr) return "no pixels";
    const std::uint32_t want =
        (static_cast<std::uint32_t>(tokens.waveform.r * 255) << 16) |
        (static_cast<std::uint32_t>(tokens.waveform.g * 255) << 8) |
        static_cast<std::uint32_t>(tokens.waveform.b * 255);
    bool wave = false;
    const int count = renderer.PixelWidth() * renderer.PixelHeight();
    for (int i = 0; i < count && !wave; ++i) {
        wave = (px[i] & 0xFFFFFFu) == want;
    }
    if (!wave) return "the waveform did not paint";
#endif
    return {};
}

}  // namespace XER::VideoEditor::Ui2
