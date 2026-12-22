#include <windows.h>
#include <windowsx.h>
#include <objbase.h>
#include <commdlg.h>
#include <dwmapi.h>
#ifdef DrawText
#undef DrawText
#endif

#include "dashboard.h"
#include "async_io/io_thread_pool.h"
#include "helper/string_utils.h"
#include "ui/rendering/windows/direct2d_renderer.h"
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
using Helper::String::Utf8ToWide;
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
    MVE::CctvSnapshot stats;
    std::string error, provider;

    void Capture(int device, const MVE::CctvOptions& options) {
        auto stream = MVE::CctvStream::Open(options, &error);
        if (!stream || stop) return;
        const auto& report = stream->Providers();
        {
            std::lock_guard lock(mutex);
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
            auto snapshot = stream->Snapshot();
            std::lock_guard lock(mutex);
            stats = std::move(snapshot);
        }
    }
};

struct App {
    MonitorView view;
    int device = 0;
    MVE::CctvOptions options;
    std::string preference = "Auto";
    std::shared_ptr<Session> session;
    AsyncIO::IO::Async::IOThreadPool capture{1};
    std::unique_ptr<UI::Rendering::Renderer> renderer;
    unsigned dpi = 96;
    int pressed = -1;
    bool software = false;

    App() { view.theme.SetVariant(UI::Theme::Variant::Dark); }
    ~App() { if (session) session->stop = true; }

    float Dip(int px) const { return px * 96.f / dpi; }

    Controls Boxes(HWND window) const {
        RECT rc{};
        GetClientRect(window, &rc);
        return LayoutControls(Dip(rc.right), Dip(rc.bottom));
    }

    int Hit(HWND window, LPARAM point) const {
        const auto boxes = Boxes(window);
        for (int i = 0; i < Count; ++i)
            if (view.Enabled(i) && boxes[i].Contains(UI::Layout::Point{
                    Dip(GET_X_LPARAM(point)), Dip(GET_Y_LPARAM(point))})) return i;
        return -1;
    }

    void Toggle() {
        view.message.clear();
        view.stats = {};
        view.bgra.clear();
        if (session) {
            session->stop = true;
            view.stopping = true;
            return;
        }
        view.running = true;
        session = std::make_shared<Session>();
        capture.Enqueue([s = session, source = device, config = options] {
            try {
                s->Capture(source, config);
            } catch (...) {
                s->error = "Camera worker failed";
            }
            s->done = true;
        });
    }

    bool Update() {
        if (!session) return false;
        if (session->done) {
            view.message = session->error;
            view.provider = preference;
            view.running = view.stopping = false;
            view.stats = {};
            view.bgra.clear();
            session.reset();
            return true;
        }
        if (view.stopping) return false;
        MVE::CctvSnapshot snapshot;
        bool changed = false;
        {
            std::lock_guard lock(session->mutex);
            snapshot = session->stats;
            if (!session->provider.empty() && view.provider != session->provider) {
                view.provider = session->provider;
                changed = true;
            }
        }
        if (view.stats.latest == snapshot.latest) return changed;
        view.stats = std::move(snapshot);
        const auto& frame = view.stats.latest;
        view.bgra.clear();
        if (frame && frame->image.Valid()) {
            view.bgra = frame->image.pixels;
            for (size_t i = 0; i < view.bgra.size(); i += 4)
                std::swap(view.bgra[i], view.bgra[i + 2]);
        }
        return true;
    }

    void SetTheme(HWND window, bool dark) {
        view.theme.SetVariant(dark ? UI::Theme::Variant::Dark : UI::Theme::Variant::Light);
        BOOL enable = dark;
        DwmSetWindowAttribute(window, 20, &enable, sizeof(enable));
    }

    void Choose(HWND window, int control) {
        if (control < 0 || !view.Enabled(control)) return;
        if (control == Start) return Toggle();
        if (control == ThemeMode)
            return SetTheme(window, view.theme.GetVariant() != UI::Theme::Variant::Dark);
        const auto b = Boxes(window)[control];
        POINT p{LONG(b.x * dpi / 96), LONG(b.Bottom() * dpi / 96)};
        ClientToScreen(window, &p);
        HMENU menu = CreatePopupMenu();
        if (!menu) return;
        std::vector<MVE::CameraDeviceInfo> cameras;
        if (control == Source) {
            cameras = MVE::EnumerateCameras();
            for (size_t i = 0; i < cameras.size(); ++i)
                AppendMenuW(menu, MF_STRING, i + 2, Utf8ToWide(cameras[i].name).c_str());
            AppendMenuW(menu, MF_STRING, 1, L"Test pattern");
        } else if (control == Provider) {
            AppendMenuW(menu, MF_STRING, 1, L"Auto (allow CPU fallback)");
            AppendMenuW(menu, MF_STRING, 2, L"DirectML only");
            AppendMenuW(menu, MF_STRING, 3, L"CUDA only");
            AppendMenuW(menu, MF_STRING, 4, L"CPU");
        } else {
            AppendMenuW(menu, MF_STRING, 1, L"Choose ONNX model...");
            AppendMenuW(menu, MF_STRING, 2, L"Off");
        }
        const int choice = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, p.x, p.y, 0, window, nullptr);
        DestroyMenu(menu);
        if (!choice) return;
        view.message.clear();
        if (control == Source) {
            device = choice == 1 ? -1 : cameras.at(choice - 2).index;
            view.source = choice == 1 ? "Test pattern" : cameras.at(choice - 2).name;
        } else if (control == Provider) {
            using P = MVE::InferenceProvider;
            const P modes[]{P::Auto, P::DirectML, P::Cuda, P::Cpu};
            const char* names[]{"Auto", "DirectML only", "CUDA only", "CPU"};
            options.inference = {modes[choice - 1], 0, choice == 1 || choice == 4};
            preference = view.provider = names[choice - 1];
        } else {
            auto& path = control == Detector ? options.detector_path : options.nsfw_path;
            auto& label = control == Detector ? view.detector : view.filter;
            if (choice == 2) {
                path.clear();
                label = "Off";
                return;
            }
            wchar_t file[32768]{};
            OPENFILENAMEW picker{};
            picker.lStructSize = sizeof(picker);
            picker.hwndOwner = window;
            picker.lpstrFilter = L"ONNX model\0*.onnx\0";
            picker.lpstrFile = file;
            picker.nMaxFile = 32768;
            picker.lpstrTitle = control == Detector ? L"Select a YOLO detector" : L"Select NSFW model (normal, nsfw)";
            picker.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST;
            if (GetOpenFileNameW(&picker)) {
                path = WideToUtf8(file);
                label = WideToUtf8(std::filesystem::path(file).filename().wstring());
            }
        }
    }

    void Render(HWND window) {
        RECT rc{};
        GetClientRect(window, &rc);
        if (!rc.right || !rc.bottom) return;
        try {
            if (!renderer) {
                if (software) renderer = std::make_unique<SoftwareRenderer>(window);
                else renderer = std::make_unique<Direct2DRenderer>(window);
            }
            renderer->SetDpi(dpi);
            Paint(*renderer, view, Dip(rc.right), Dip(rc.bottom));
        } catch (...) {
            renderer.reset();
            if (software) throw;
            software = true;
            Render(window);
        }
    }
};

LRESULT CALLBACK WindowProc(HWND window, UINT msg, WPARAM key, LPARAM param) {
    if (msg == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(param);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }
    auto* app = reinterpret_cast<App*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!app) return DefWindowProcW(window, msg, key, param);
    auto& v = app->view;
    try {
        switch (msg) {
        case WM_CREATE:
            app->dpi = GetDpiForWindow(window);
            app->SetTheme(window, true);
            SetTimer(window, 1, 33, nullptr);
            return 0;
        case WM_GETMINMAXINFO:
            reinterpret_cast<MINMAXINFO*>(param)->ptMinTrackSize =
                {MulDiv(800, app->dpi, 96), MulDiv(590, app->dpi, 96)};
            return 0;
        case WM_DPICHANGED: {
            app->dpi = LOWORD(key);
            auto* rc = reinterpret_cast<RECT*>(param);
            SetWindowPos(window, nullptr, rc->left, rc->top, rc->right - rc->left,
                         rc->bottom - rc->top, SWP_NOZORDER | SWP_NOACTIVATE);
            break;
        }
        case WM_TIMER:
            if (!app->Update()) return 0;
            break;
        case WM_MOUSEMOVE: {
            const int next = app->Hit(window, param);
            SetCursor(LoadCursorW(nullptr, next >= 0 ? IDC_HAND : IDC_ARROW));
            if (next == v.hover) return 0;
            v.hover = next;
            TRACKMOUSEEVENT track{sizeof(TRACKMOUSEEVENT), TME_LEAVE, window, 0};
            TrackMouseEvent(&track);
            break;
        }
        case WM_MOUSELEAVE: v.hover = -1; break;
        case WM_LBUTTONDOWN:
            app->pressed = v.focus = app->Hit(window, param);
            SetCapture(window);
            break;
        case WM_LBUTTONUP: {
            int selected = std::exchange(app->pressed, -1);
            ReleaseCapture();
            if (selected == app->Hit(window, param)) app->Choose(window, selected);
            break;
        }
        case WM_CAPTURECHANGED: app->pressed = -1; return 0;
        case WM_KEYDOWN:
            if (param & (1L << 30)) return 0;
            if (key == VK_TAB) {
                const bool back = GetKeyState(VK_SHIFT) < 0;
                do {
                    v.focus = (v.focus + Count + (back ? -1 : 1)) % Count;
                } while (!v.Enabled(v.focus));
            } else if (key == VK_SPACE || key == VK_RETURN) app->Choose(window, v.focus);
            else if (key == VK_ESCAPE && v.running) app->Choose(window, Start);
            break;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            BeginPaint(window, &ps);
            EndPaint(window, &ps);
            app->Render(window);
            return 0;
        }
        case WM_DESTROY:
            KillTimer(window, 1);
            if (app->session) app->session->stop = true;
            PostQuitMessage(0);
            return 0;
        default: return DefWindowProcW(window, msg, key, param);
        }
        InvalidateRect(window, nullptr, FALSE);
    } catch (...) {
        MessageBoxW(window, L"Unable to render the monitor.", L"AI Security", MB_ICONERROR);
        DestroyWindow(window);
    }
    return 0;
}

int SelfTest() {
    SoftwareRenderer r(nullptr);
    App app;
    app.device = -1;
    app.Toggle();
    for (int i = 0; i < 200 && !app.view.stats.latest; ++i) {
        std::this_thread::sleep_for(20ms);
        app.Update();
    }
    if (!app.view.stats.latest || app.view.bgra.empty()) return 2;
    for (unsigned dpi : {96u, 144u, 192u}) {
        r.SetDpi(dpi);
        Paint(r, app.view, 860, 580);
        if (!r.Pixels() || r.PixelWidth() != int(860 * dpi / 96)) return 3;
        const auto pixel = [&](int x, int y) { return r.Pixels()[y * dpi / 96 * r.PixelWidth() + x * dpi / 96]; };
        const auto center = pixel(282, 250);
        if ((center & 0xff) < 60 || ((center >> 16) & 0xff) != 23) return 4;
        app.view.theme.SetVariant(UI::Theme::Variant::Light);
        Paint(r, app.view, 860, 580);
        if ((pixel(1, 1) & 0xff) < 225) return 5;
        app.view.theme.SetVariant(UI::Theme::Variant::Dark);
    }
    app.Toggle();
    r.BeginFrame({0, 0, 300, 300});
    const uint32_t white = 0xffffffff;
    for (unsigned id = 0; id < 520; ++id)
        if (!r.DrawResourcePixels(&white, id, 1, 1, {1, 1, 24, 24}, 1, 4)) return 6;
    r.EndFrame();
    return 0;
}
}  // namespace

int Run(HINSTANCE instance, std::wstring_view args, int show) {
    if (args == L"--self-test") return SelfTest();
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    App app;
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = WindowProc;
    wc.lpszClassName = L"XER.AISecurity";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    if (!RegisterClassW(&wc)) return 1;
    const auto dpi = GetDpiForSystem();
    HWND window = CreateWindowExW(0, wc.lpszClassName, L"AI Security", WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, std::min(GetSystemMetrics(SM_CXSCREEN), MulDiv(1180, dpi, 96)),
        std::min(GetSystemMetrics(SM_CYSCREEN), MulDiv(760, dpi, 96)), nullptr, nullptr, instance, &app);
    if (!window) return 1;
    ShowWindow(window, show);
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return int(message.wParam);
}
}  // namespace XER::Security

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR args, int show) {
    const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    int result = 1;
    try { result = XER::Security::Run(instance, args, show); }
    catch (...) { if (std::wstring_view(args) != L"--self-test") MessageBoxW(nullptr, L"Startup failed.", L"AI Security", MB_ICONERROR); }
    if (SUCCEEDED(hr)) CoUninitialize();
    return result;
}
