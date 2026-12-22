#include <windows.h>
#include <objbase.h>
#include <commdlg.h>
#ifdef DrawText
#undef DrawText
#endif

#include "dashboard.h"
#include "async_io/io_thread_pool.h"
#include "helper/string_utils.h"
#include "ui/core/application.h"
#include "ui/core/window.h"
#include "ui/widgets/widget_tree.h"
#include "ui/rendering/windows/software_renderer.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <thread>
#include <utility>

namespace XER::Security {
namespace {
using namespace std::chrono_literals;
using namespace UI::Rendering::Windows;
using UI::Layout::Rect;
using Helper::String::WideToUtf8;

MVE::RgbaImage Pattern(unsigned tick) {
    MVE::RgbaImage frame(640, 360);
    for (int y = 0; y < frame.height; ++y) {
        for (int x = 0; x < frame.width; ++x) {
            auto* p = frame.Pixel(x, y);
            const bool stripe = (x + tick * 18) % 640 < 96;
            const bool grid = x % 40 == 0 || y % 40 == 0;
            p[0] = grid ? 90 : 23;
            p[1] = stripe ? 190 : grid ? 105 : 53;
            p[2] = stripe ? 150 : grid ? 120 : 76;
            p[3] = 255;
        }
    }
    return frame;
}

struct Session {
    std::atomic<bool> stop{false}, done{false};
    std::mutex mutex;
    std::shared_ptr<MVE::CctvStream> analyzer;
    std::string error, provider;

    void Capture(int device, const MVE::CctvOptions& options) {
        std::shared_ptr<MVE::CctvStream> stream = MVE::CctvStream::Open(options, &error);
        if (!stream || stop) return;
        const auto& report = stream->Providers();
        {
            std::lock_guard lock(mutex);
            analyzer = stream;
            provider = report.objects.selected;
            if (!report.nsfw.selected.empty() && report.nsfw.selected != provider) {
                if (!provider.empty()) provider += " / ";
                provider += report.nsfw.selected;
            }
            if (provider.empty()) provider = "Motion only";
        }
        MVE::CameraCapture camera;
        if (device >= 0 && !camera.Open(device, 1280, 720, &error)) return;
        unsigned tick = 0;
        while (!stop) {
            MVE::RgbaImage image;
            if (device < 0) {
                image = Pattern(tick++);
                std::this_thread::sleep_for(50ms);
            } else if (!camera.GrabFrame(image, &error)) {
                if (!error.empty()) return;
                std::this_thread::sleep_for(5ms);
                continue;
            }
            if (!stream->Submit(std::move(image))) {
                error = "Invalid camera frame";
                return;
            }
        }
    }
};

// Window owns the event loop, DPI, renderer selection, input and focus.
class Monitor {
public:
    std::shared_ptr<Dashboard> panel = std::make_shared<Dashboard>();

    void Attach(UI::Core::Window& window) {
        window.SetTheme(UI::Theme::Variant::Dark);
        window.SetSizeLimits(970, 626, 0, 0);
        window.SetContent(panel);
        window.SetEventBus(panel->Events());
        window.SetStyleSheet(Dashboard::Styles());
        panel->refresh->SetOnClick([this] { Refresh(); });
        panel->detector->SetOnClick([this, &window] { ChooseModel(window, false); });
        panel->filter->SetOnClick([this, &window] { ChooseModel(window, true); });
        panel->clear_detector->SetOnClick([this] { SetModel(false, L""); });
        panel->clear_filter->SetOnClick([this] { SetModel(true, L""); });
        panel->theme->SetOnClick([this, &window] {
            dark_ = !dark_;
            window.SetTheme(dark_ ? UI::Theme::Variant::Dark : UI::Theme::Variant::Light);
            panel->theme->SetText(dark_ ? "Light mode" : "Dark mode");
        });
        panel->start->SetOnClick([this] { Toggle(); });
        Refresh();
        window.SetFrameCallback([this] { Update(); }, 33);
    }

    ~Monitor() { if (session_) session_->stop = true; }

    void Toggle() {
        last_ = {};
        selected_.clear();
        if (session_) {
            session_->stop = true;
            panel->Update({}, true, true, {}, {});
            return;
        }
        const int index = panel->source->GetSelectedIndex();
        if (index < 0 || index > int(cameras_.size())) return;
        const int device = index == int(cameras_.size()) ? -1 : cameras_[index].index;
        using P = MVE::InferenceProvider;
        const P modes[]{P::Auto, P::DirectML, P::Cuda, P::Cpu};
        const int mode = std::clamp(panel->provider->GetSelectedIndex(), 0, 3);
        options_.inference = {modes[mode], 0, mode == 0 || mode == 3};
        panel->Update({}, true, false, {}, {});
        session_ = std::make_shared<Session>();
        capture_.Enqueue([s = session_, device, config = options_] {
            try {
                s->Capture(device, config);
            } catch (...) {
                s->error = "Camera worker failed";
            }
            s->done = true;
        });
    }

    void Update() {
        if (!session_) return;
        if (session_->done) {
            panel->Update({}, false, false, session_->error, {});
            session_.reset();
            last_ = {};
            return;
        }
        if (session_->stop) return;
        MVE::CctvSnapshot snapshot;
        std::string provider;
        {
            std::lock_guard lock(session_->mutex);
            if (session_->analyzer) snapshot = session_->analyzer->Snapshot();
            provider = session_->provider;
        }
        if (snapshot.latest == last_.latest && provider == selected_) return;
        last_ = std::move(snapshot);
        selected_ = std::move(provider);
        panel->Update(last_, true, false, {}, selected_);
    }

    const MVE::CctvSnapshot& Stats() const { return last_; }

private:
    void Refresh() {
        if (session_) return;
        cameras_ = MVE::EnumerateCameras();
        std::vector<std::string> names;
        for (const auto& camera : cameras_)
            names.push_back(camera.name.empty() ? "Camera " + std::to_string(camera.index) : camera.name);
        names.emplace_back("Test pattern");
        panel->source->SetOptions(std::move(names));
        panel->source->SetSelectedIndex(0);
    }

    void SetModel(bool filter, const std::wstring& path) {
        if (session_) return;
        auto& config = filter ? options_.nsfw_path : options_.detector_path;
        config = WideToUtf8(path);
        auto& button = filter ? panel->filter : panel->detector;
        button->SetText(path.empty() ? "Choose model" :
                        WideToUtf8(std::filesystem::path(path).filename().wstring()));
        button->SetTooltip(config);
    }

    void ChooseModel(UI::Core::Window& window, bool filter) {
        if (session_) return;
        wchar_t file[32768]{};
        OPENFILENAMEW picker{};
        picker.lStructSize = sizeof(picker);
        picker.hwndOwner = window.GetHWND();
        picker.lpstrFilter = L"ONNX model\0*.onnx\0";
        picker.lpstrFile = file;
        picker.nMaxFile = 32768;
        picker.lpstrTitle = filter ? L"Select NSFW model (normal, nsfw)" : L"Select a YOLO detector";
        picker.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST;
        if (GetOpenFileNameW(&picker)) SetModel(filter, file);
    }

    bool dark_ = true;
    std::vector<MVE::CameraDeviceInfo> cameras_;
    MVE::CctvOptions options_;
    MVE::CctvSnapshot last_;
    std::string selected_;
    std::shared_ptr<Session> session_;
    AsyncIO::IO::Async::IOThreadPool capture_{1};
};

int SelfTest() {
    SoftwareRenderer r(nullptr);
    Monitor monitor;
    auto& panel = monitor.panel;
    panel->source->SetOptions({"Test pattern"});
    panel->source->SetSelectedIndex(0);
    panel->start->SetOnClick([&monitor] { monitor.Toggle(); });
    auto events = panel->Events();
    W::WidgetTree tree;
    tree.SetEventBus(events.get());
    tree.SetRoot(panel);
    tree.SetStyleSheet(Dashboard::Styles());
    UI::Theme::Provider theme;
    theme.SetVariant(UI::Theme::Variant::Dark);
    tree.Layout({0, 0, 1040, 640}, theme.GetTokens());
    W::Event click;
    click.type = W::Event::Type::Click;
    click.mouse_button = W::MouseButton::Left;
    const Rect b = panel->start->GetBounds();
    click.position = {b.x + 15, b.y + 15};
    tree.HandleEvent(click);
    if (panel->source->IsEnabled()) return 2;
    for (int i = 0; i < 200 && !monitor.Stats().latest; ++i) {
        std::this_thread::sleep_for(20ms);
        monitor.Update();
    }
    if (!monitor.Stats().latest || !monitor.Stats().latest->image.Valid()) return 3;
    for (unsigned dpi : {96u, 144u, 192u}) {
        r.SetDpi(dpi);
        for (auto variant : {UI::Theme::Variant::Dark, UI::Theme::Variant::Light}) {
            theme.SetVariant(variant);
            r.SetClearColor(theme.GetTokens().background);
            tree.Layout({0, 0, 1040, 640}, theme.GetTokens());
            tree.Render(r, theme.GetTokens());
            if (!r.Pixels() || r.PixelWidth() != int(1040 * dpi / 96)) return 4;
            const auto preview = panel->Preview()->GetBounds();
            const auto x = int((preview.x + preview.width / 2) * dpi / 96);
            const auto y = int((preview.y + preview.height / 2) * dpi / 96);
            // The pattern has grid lines and a moving stripe. Inspect a
            // region so a grid intersection cannot fail a valid preview.
            int hits = 0;
            for (int row = y - 10; row < y + 10; ++row) {
                for (int col = x - 10; col < x + 10; ++col) {
                    const auto pixel = r.Pixels()[row * r.PixelWidth() + col];
                    if (((pixel >> 16) & 255) == 23 && (pixel & 255) >= 76) ++hits;
                }
            }
            if (hits < 240) return 5;
            const bool light = variant == UI::Theme::Variant::Light;
            if (((r.Pixels()[0] & 255) > 200) != light) return 6;
        }
    }
    monitor.Toggle();
    r.BeginFrame({0, 0, 300, 300});
    const uint32_t white = 0xffffffff;
    for (unsigned id = 0; id < 520; ++id)
        if (!r.DrawResourcePixels(&white, id, 1, 1, {1, 1, 24, 24}, 1, 4)) return 7;
    r.EndFrame();
    return 0;
}
}  // namespace

int Run(std::wstring_view args) {
    if (args == L"--self-test") return SelfTest();
    auto& app = UI::Core::Application::Instance();
    app.SetRenderWorkerCount(0);
    if (!app.Initialize()) return 1;
    app.SetAppName("AI Security");
    int result = 1;
    {
        Monitor monitor;
        UI::Core::Window window;
        if (window.Create("AI Security", 1180, 720)) {
            monitor.Attach(window);
            window.Show();
            result = app.Run();
        }
    }
    app.Shutdown();
    return result;
}
}  // namespace XER::Security

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR args, int) {
    const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    int result = 1;
    try { result = XER::Security::Run(args); }
    catch (...) {
        if (std::wstring_view(args) != L"--self-test")
            MessageBoxW(nullptr, L"Startup failed.", L"AI Security", MB_ICONERROR);
    }
    if (SUCCEEDED(hr)) CoUninitialize();
    return result;
}
