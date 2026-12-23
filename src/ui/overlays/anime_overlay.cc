// anime_overlay.cc — see anime_overlay.h.
#ifdef _WIN32
#include "anime_overlay.h"

#include <windows.h>

#include <atomic>
#include <memory>
#include <thread>

#include "../rendering/windows/software_renderer.h"
#include "../widgets/anime_girl.h"
#include "../widgets/widget_tree.h"

namespace XER::UI::Overlays {
namespace {

constexpr int kWidth = 200;
constexpr int kHeight = 280;
constexpr int kMargin = 24;
constexpr UINT kTimerMs = 33;

struct Companion {
    HWND host = nullptr;
    HWND hwnd = nullptr;
    HDC memdc = nullptr;
    HBITMAP dib = nullptr;
    void* dib_bits = nullptr;
    Widgets::WidgetTree tree;
    std::shared_ptr<Widgets::AnimeGirl> girl;
    std::unique_ptr<Rendering::Windows::SoftwareRenderer> renderer;
    Theme::Tokens tokens;
    std::thread thread;
    std::atomic<bool> stop{false};
    bool dirty = true;
};

Companion g_c;   // one companion per process — the browser has one shell

void Present(Companion& c) {
    // Render the tree into the software rasterizer, then blit per-pixel
    // alpha. Clear color is transparent — only her body produces alpha.
    c.renderer->SetClearColor({0, 0, 0, 0});
    c.tree.Render(*c.renderer, c.tokens);
    const std::uint32_t* px = c.renderer->Pixels();
    if (px == nullptr) return;
    const int w = c.renderer->PixelWidth();
    const int h = c.renderer->PixelHeight();
    if (w <= 0 || h <= 0) return;
    // Copy into the DIB (bottom-up rows for GDI).
    const int stride = w;
    for (int y = 0; y < h; ++y) {
        std::uint32_t* row =
            static_cast<std::uint32_t*>(c.dib_bits) + (h - 1 - y) * stride;
        const std::uint32_t* src = px + y * stride;
        for (int x = 0; x < w; ++x) {
            const std::uint32_t p = src[x];
            const unsigned a = (p >> 24) & 0xff;
            // Premultiply for UpdateLayeredWindow.
            const unsigned r = ((p >> 16) & 0xff) * a / 255;
            const unsigned g = ((p >> 8) & 0xff) * a / 255;
            const unsigned b = (p & 0xff) * a / 255;
            row[x] = (a << 24) | (r << 16) | (g << 8) | b;
        }
    }
    HDC screen = GetDC(nullptr);
    POINT dst{}; SIZE size{w, h}; POINT src{0, 0};
    RECT rc{};
    GetWindowRect(c.hwnd, &rc);
    dst.x = rc.left; dst.y = rc.top;
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(c.hwnd, screen, &dst, &size, c.memdc, &src, 0,
                        &blend, ULW_ALPHA);
    ReleaseDC(nullptr, screen);
}

void DockToHost(Companion& c) {
    RECT hr{};
    if (!GetWindowRect(c.host, &hr)) return;
    const int x = hr.right - kWidth - kMargin;
    const int y = hr.bottom - kHeight - kMargin;
    RECT cr{};
    GetWindowRect(c.hwnd, &cr);
    if (cr.left != x || cr.top != y) {
        SetWindowPos(c.hwnd, HWND_TOPMOST, x, y, kWidth, kHeight,
                     SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
    // Follow the host's visibility — minimized host hides the companion.
    const bool host_visible = IsWindowVisible(c.host) &&
                              !IsIconic(c.host);
    if (!host_visible) {
        ShowWindow(c.hwnd, SW_HIDE);
    } else if (!IsWindowVisible(c.hwnd)) {
        ShowWindow(c.hwnd, SW_SHOWNOACTIVATE);
    }
}

void PollCursor(Companion& c) {
    // Global cursor in overlay-local design coords — her pupils track it
    // even though the click-through overlay never receives input.
    POINT pt{};
    GetCursorPos(&pt);
    RECT rc{};
    GetWindowRect(c.hwnd, &rc);
    Widgets::Event move;
    move.type = Widgets::Event::Type::MouseMove;
    move.position = {static_cast<float>(pt.x - rc.left),
                     static_cast<float>(pt.y - rc.top)};
    c.girl->HandleEvent(move);
}

void ThreadMain(Companion& c) {
    WNDCLASSW wc{};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"XERAnimeCompanion";
    RegisterClassW(&wc);
    c.hwnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW |
            WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
        wc.lpszClassName, L"", WS_POPUP, 0, 0, kWidth, kHeight,
        nullptr, nullptr, wc.hInstance, nullptr);
    if (!c.hwnd) return;

    // DIB section backing the layered presentation.
    HDC screen = GetDC(nullptr);
    c.memdc = CreateCompatibleDC(screen);
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = kWidth;
    bmi.bmiHeader.biHeight = kHeight;   // bottom-up
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    c.dib = CreateDIBSection(screen, &bmi, DIB_RGB_COLORS, &c.dib_bits,
                             nullptr, 0);
    ReleaseDC(nullptr, screen);
    if (!c.dib) return;
    SelectObject(c.memdc, c.dib);

    // Headless widget tree hosting the girl — same driving pattern the
    // widget tests use.
    c.girl = Widgets::AnimeGirl::Create();
    c.tree.SetRoot(c.girl);
    c.girl->Layout({0, 0, static_cast<float>(kWidth),
                    static_cast<float>(kHeight)});
    c.tokens = Theme::Tokens{};
    c.renderer = std::make_unique<Rendering::Windows::SoftwareRenderer>(
        nullptr);

    DockToHost(c);
    ShowWindow(c.hwnd, SW_SHOWNOACTIVATE);

    MSG msg{};
    while (!c.stop.load()) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { c.stop = true; break; }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!IsWindow(c.host)) break;   // host died — companion follows
        DockToHost(c);
        PollCursor(c);
        c.tree.Tick(kTimerMs / 1000.0);
        Present(c);
        Sleep(kTimerMs);
    }
    if (c.hwnd) DestroyWindow(c.hwnd);
    if (c.dib) DeleteObject(c.dib);
    if (c.memdc) DeleteDC(c.memdc);
    c.hwnd = nullptr;
    c.dib = nullptr;
    c.memdc = nullptr;
}

}  // namespace

void ShowAnimeCompanion(void* host_window) {
    if (g_c.thread.joinable() || host_window == nullptr) return;
    g_c.host = static_cast<HWND>(host_window);
    g_c.stop = false;
    g_c.tree = Widgets::WidgetTree{};
    g_c.thread = std::thread([] { ThreadMain(g_c); });
}

void HideAnimeCompanion() {
    if (!g_c.thread.joinable()) return;
    g_c.stop = true;
    g_c.thread.join();
}

bool AnimeCompanionVisible() {
    return g_c.thread.joinable() && g_c.hwnd != nullptr &&
           IsWindowVisible(g_c.hwnd);
}

}  // namespace XER::UI::Overlays
#endif  // _WIN32
