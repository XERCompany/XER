// xer_browser_shell.cc — entry point of the XERBrowserShell exe.
//
// Role 1 (primary): CEF browser-subprocess replacement. Host apps set
// settings.browser_subprocess_path to this exe (cef_runtime.cc prefers
// it over stock bootstrap.exe when deployed alongside); every
// --type=renderer/gpu/utility invocation lands in CefExecuteProcess
// below, whose app injects the `xer` src/ API object into each page.
//
// Role 2: standalone browser — `xer_browser_shell.exe <url>` opens a
// plain window; handy for testing the xer.* command surface without
// launching the video editor.
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>

#if defined(XER_HAS_CEF)
#include <filesystem>
#include <fstream>
#include <string>

#include <shlobj.h>

#include "include/base/cef_bind.h"
#include "include/base/cef_callback.h"
#include "include/cef_app.h"
#include "include/cef_client.h"
#include "include/wrapper/cef_closure_task.h"

#include "cef_runtime.h"
#include "shell_commands.h"
#include "shell_render.h"
#include "overlays/anime_overlay.h"

namespace {

// Minimal browser-process client for standalone mode: lifespan (quit
// when the last browser closes), title propagation, and the shell
// command dispatcher so xer.call works in standalone pages too.
// Settings helpers defined below in this namespace.
bool VideoScanEnabled();
void SetVideoScanEnabled(bool enabled);

class XERShellClient final : public CefClient,
                             public CefDisplayHandler,
                             public CefLifeSpanHandler,
                             public CefRequestHandler {
public:
    explicit XERShellClient(HWND hwnd) : hwnd_(hwnd) {}

    CefRefPtr<CefDisplayHandler> GetDisplayHandler() override {
        return this;
    }
    CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override {
        return this;
    }
    CefRefPtr<CefRequestHandler> GetRequestHandler() override {
        return this;
    }

    // XBrowser ships without the experimental browser surface — no flags,
    // no internals — so every navigation to one is cancelled here.
    bool OnBeforeBrowse(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>,
                        CefRefPtr<CefRequest> request, bool,
                        bool) override {
        return XER::Cef::IsBlockedInternalPage(request->GetURL().ToString());
    }

    void OnTitleChange(CefRefPtr<CefBrowser>,
                       const CefString& title) override {
        SetWindowTextW(hwnd_, title.ToWString().c_str());
    }
    void OnAfterCreated(CefRefPtr<CefBrowser> browser) override {
        browser_ = browser;
        // Sync the video-scan settings toggle into the fresh renderer —
        // the capture loop self-gates on it.
        CefRefPtr<CefProcessMessage> msg =
            CefProcessMessage::Create("xer_scan_config");
        msg->GetArgumentList()->SetBool(0, VideoScanEnabled());
        browser->GetMainFrame()->SendProcessMessage(PID_RENDERER, msg);
    }
    void OnBeforeClose(CefRefPtr<CefBrowser>) override {
        browser_ = nullptr;
        CefQuitMessageLoop();
    }
    bool OnProcessMessageReceived(
        CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
        CefProcessId,
        CefRefPtr<CefProcessMessage> message) override {
        if (message->GetName() == "xer_scan_hit") {
            // A video-frame scan hit: surface it in the title bar and the
            // debug log. Overlay/callback UX is a host-app concern — the
            // shell demonstrates the minimal honest surface.
            CefRefPtr<CefListValue> a = message->GetArgumentList();
            if (a && a->GetSize() >= 2) {
                const std::string text = a->GetString(0).ToString();
                const std::string format = a->GetString(1).ToString();
                const std::string note = "scan [" + format + "]: " + text;
                OutputDebugStringA(("XERBrowser " + note + "\n").c_str());
                const std::wstring title =
                    L"XER Browser — " + std::wstring(note.begin(), note.end());
                SetWindowTextW(hwnd_, title.c_str());
            }
            return true;
        }
        return XER::Cef::HandleShellMessage(browser, frame, message);
    }

    CefRefPtr<CefBrowser> Browser() const { return browser_; }

private:
    HWND hwnd_;
    CefRefPtr<CefBrowser> browser_;

    XERShellClient(const XERShellClient&) = delete;
    XERShellClient& operator=(const XERShellClient&) = delete;

    IMPLEMENT_REFCOUNTING(XERShellClient);
};

XERShellClient* g_client = nullptr;   // set at window creation

LRESULT CALLBACK ShellWndProc(HWND hwnd, UINT msg, WPARAM wp,
                              LPARAM lp) {
    if (msg == WM_SIZE && g_client != nullptr &&
        g_client->Browser()) {
        const HWND child =
            g_client->Browser()->GetHost()->GetWindowHandle();
        if (child != nullptr) {
            MoveWindow(child, 0, 0, LOWORD(lp), HIWORD(lp), TRUE);
        }
        return 0;
    }
    if (msg == WM_CLOSE && g_client != nullptr &&
        g_client->Browser()) {
        g_client->Browser()->GetHost()->CloseBrowser(false);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

std::wstring ExePath() {
    wchar_t buf[MAX_PATH]{};
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return buf;
}

std::string UrlFromCommandLine() {
    int argc = 0;
    LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::string url;
    if (wargv != nullptr) {
        for (int i = 1; i < argc; ++i) {
            if (wargv[i][0] == L'-') continue;   // skip CEF flags
            char buf[2048]{};
            WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, buf,
                                sizeof buf, nullptr, nullptr);
            url = buf;
        }
        LocalFree(wargv);
    }
    return url.empty() ? "about:blank" : url;
}

// ---- video-scan browser settings -----------------------------------------
// Persisted in %APPDATA%/XERBrowser/settings.json as a single-bool document
// � the browser-settings toggle the capture loop honors in every renderer.
// --video-scan=off on the command line overrides the stored value for the
// run without rewriting the file (kiosk-style forced-off).

std::filesystem::path SettingsPath() {
    wchar_t* roaming = nullptr;
    std::filesystem::path base;
    if (SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr,
                             &roaming) == S_OK && roaming != nullptr) {
        base = roaming;
        CoTaskMemFree(roaming);
    }
    if (base.empty()) {
        base = std::filesystem::temp_directory_path();
    }
    return base / "XERBrowser" / "settings.json";
}

bool VideoScanEnabled() {
    static const bool enabled = [] {
        // Command line first � explicit operator intent beats storage.
        int argc = 0;
        LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &argc);
        bool forced_off = false;
        if (wargv != nullptr) {
            for (int i = 1; i < argc; ++i) {
                if (wcscmp(wargv[i], L"--video-scan=off") == 0) {
                    forced_off = true;
                }
            }
            LocalFree(wargv);
        }
        if (forced_off) {
            return false;
        }
        std::ifstream in(SettingsPath());
        if (!in) {
            return true;   // feature on by default
        }
        std::string json((std::istreambuf_iterator<char>(in)),
                         std::istreambuf_iterator<char>());
        return json.find("\"video_scan\":false") == std::string::npos &&
               json.find("\"video_scan\": false") == std::string::npos;
    }();
    return enabled;
}

void SetVideoScanEnabled(bool enabled) {
    std::error_code ec;
    std::filesystem::create_directories(SettingsPath().parent_path(), ec);
    std::ofstream out(SettingsPath(), std::ios::trunc);
    out << "{\"video_scan\":" << (enabled ? "true" : "false") << "}\n";
    // Broadcast into every live renderer through the main browser.
    if (g_client != nullptr && g_client->Browser()) {
        CefRefPtr<CefProcessMessage> msg =
            CefProcessMessage::Create("xer_scan_config");
        msg->GetArgumentList()->SetBool(0, enabled);
        g_client->Browser()->GetMainFrame()->SendProcessMessage(
            PID_RENDERER, msg);
    }
}

}  // namespace

int RunShell(HINSTANCE instance) {
    CefMainArgs main_args(instance);
    CefRefPtr<CefApp> app = XER::Cef::CreateBrowserShellApp();

    // Subprocess role (--type=renderer/gpu/utility): never returns.
    const int code =
        CefExecuteProcess(main_args, app.get(), nullptr);
    if (code >= 0) {
        return code;
    }

    // Browser process — standalone window mode. Subprocesses respawn
    // this same exe so the renderer-side xer object is injected too.
    CefSettings settings;
    settings.no_sandbox = true;
    CefString(&settings.browser_subprocess_path) =
        CefString(ExePath());
    const std::string dir =
        std::filesystem::path(ExePath()).parent_path().string();
    CefString(&settings.resources_dir_path) = CefString(dir);
    CefString(&settings.locales_dir_path) =
        CefString(dir + "\\locales");
    settings.log_severity = LOGSEVERITY_WARNING;
    if (!CefInitialize(main_args, settings, app.get(), nullptr)) {
        return 1;
    }

    WNDCLASSW wc{};
    wc.lpfnWndProc = ShellWndProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)); // IDC_ARROW
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    wc.lpszClassName = L"XERBrowserShell";
    RegisterClassW(&wc);

    HWND hwnd = CreateWindowExW(
        0, wc.lpszClassName, L"XER Browser Shell",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT,
        CW_USEDEFAULT, 1200, 800, nullptr, nullptr, instance,
        nullptr);
    if (hwnd == nullptr) {
        CefShutdown();
        return 1;
    }
    ShowWindow(hwnd, SW_SHOW);

    // Browser-settings command surface: pages (and the future settings
    // UI) flip the video scanner through xer.call � persists to disk and
    // broadcasts into every renderer.
    XER::Cef::RegisterShellCommand(
        "browser.setVideoScan", [](const std::string& args) -> std::string {
            const bool enabled =
                args.find("false") == std::string::npos;
            SetVideoScanEnabled(enabled);
            return std::string("{\"ok\":true,\"video_scan\":") +
                   (enabled ? "true" : "false") + "}";
        });
    XER::Cef::RegisterShellCommand(
        "browser.getVideoScan", [](const std::string&) -> std::string {
            return std::string("{\"ok\":true,\"video_scan\":") +
                   (VideoScanEnabled() ? "true" : "false") + "}";
        });

    CefRefPtr<XERShellClient> client = new XERShellClient(hwnd);
    g_client = client.get();

    CefWindowInfo info;
    RECT rc;
    GetClientRect(hwnd, &rc);
    info.SetAsChild(hwnd, CefRect(0, 0, rc.right, rc.bottom));
    CefBrowserSettings bs;
    CefBrowserHost::CreateBrowser(info, client,
                                  CefString(UrlFromCommandLine()), bs,
                                  nullptr, nullptr);

    // The anime companion docks to the shell window � transparent,
    // click-through, following the cursor with her gaze.
    XER::UI::Overlays::ShowAnimeCompanion(hwnd);

    CefRunMessageLoop();
    XER::UI::Overlays::HideAnimeCompanion();
    g_client = nullptr;
    CefShutdown();
    return 0;
}

#else   // !XER_HAS_CEF

int RunShell(HINSTANCE) {
    MessageBoxW(nullptr,
                L"XERBrowserShell was built without CEF support "
                L"(binary distribution missing at configure time).",
                L"XER Browser Shell", MB_ICONWARNING | MB_OK);
    return 1;
}

#endif  // XER_HAS_CEF

// The project links every WIN32 exe with /ENTRY:mainCRTStartup, so the
// entry point is plain main() — grab the HINSTANCE off the module handle.
int main() {
    return RunShell(GetModuleHandleW(nullptr));
}

#endif  // _WIN32
