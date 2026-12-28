#include <windows.h>
#include <shlobj.h>
#include <shellapi.h>
#ifdef DrawText
#undef DrawText
#endif

#include <algorithm>
#include <chrono>
#include <future>
#include <mutex>
#include <thread>

#include "download.h"
#include "panel.h"
#include "cef/cef_host.h"
#include "cef/cef_runtime.h"
#include "content/opendialog/opendialog.h"
#include "helper/path_utils.h"
#include "helper/string_utils.h"
#include "ui/core/application.h"
#include "ui/core/window.h"
#include "ui/motion/motion.h"
#include "ui/theme/theme.h"

namespace XER::YouTube {
namespace {
using namespace std::chrono_literals;
using Helper::String::Utf8ToWide;
using Helper::String::WideToUtf8;

class Controller {
   public:
    void Attach(UI::Core::Window& window) {
        window.SetSizeLimits(790, 490, 0, 0);
        window.SetTheme(UI::Theme::Variant::Dark);
        window.SetContent(panel_);
        window.SetStyleSheet(Panel::Styles());
        window.SetOnClose([this] {
            stop_ = true;
            browser_.Close();
        });
        window.SetFrameCallback([this, &window] { Tick(window.GetHWND()); }, 33);
        panel_->theme->SetOnClick([this, &window] {
            dark_ = !dark_;
            window.SetTheme(dark_ ? UI::Theme::Variant::Dark : UI::Theme::Variant::Light);
            panel_->theme->SetText(dark_ ? "Светлая тема" : "Тёмная тема");
        });
        panel_->browse->SetOnClick([this, &window] {
            Content::OpenDialog::Options options;
            options.owner = window.GetHWND();
            options.title = "Куда сохранить видео";
            options.default_directory = panel_->folder->GetText();
            const auto result = Content::OpenDialog::OpenDirectoryWrite(options);
            if (result.confirmed && !result.paths.empty()) SetFolder(result.paths.front());
            if (!result.error.empty()) Status(result.error);
        });
        panel_->open->SetOnClick([this] {
            const auto folder = Utf8ToWide(panel_->folder->GetText());
            if (!folder.empty())
                ShellExecuteW(nullptr, L"open", folder.c_str(), nullptr, nullptr, SW_SHOW);
        });
        panel_->studio->SetOnClick([] {
            ShellExecuteW(nullptr, L"open", L"https://studio.youtube.com/", nullptr, nullptr,
                          SW_SHOW);
        });
        panel_->takeout->SetOnClick([] {
            ShellExecuteW(nullptr, L"open", L"https://takeout.google.com/", nullptr, nullptr,
                          SW_SHOW);
        });
        panel_->link->SetOnValueChanged([this](const auto&) {
            if (job_.valid()) return;
            choices_.clear();
            RefreshFormats();
            HidePreview();
        });
        panel_->link->SetOnSubmit([this] { Begin(true); });
        panel_->inspect->SetOnClick([this] { Begin(true); });
        panel_->rights->SetOnChanged([this](bool) { RefreshControls(); });
        panel_->download->SetOnClick([this] { Begin(false); });
        panel_->cancel->SetOnClick([this] {
            stop_ = true;
            Status("Отмена…");
        });
        panel_->show->SetOnClick([this, &window] { ShowPreview(window.GetHWND()); });
        panel_->hide->SetOnClick([this] { HidePreview(); });
        PWSTR path = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &path))) {
            SetFolder(WideToUtf8(path));
            CoTaskMemFree(path);
        }
        panel_->hide->SetEnabled(false);
        RefreshFormats();
        RefreshControls();
        Status(available_ ? "Вставьте ссылку и нажмите «Форматы» или выберите «Авто»."
                          : "Добавьте yt-dlp.exe рядом с программой и перезапустите её.");
    }

    ~Controller() {
        stop_ = true;
        if (job_.valid()) job_.wait();
        browser_.Close();
    }

   private:
    void Status(const std::string& message) {
        panel_->status->SetText(message);
        panel_->status->SetTooltip(message);
    }

    void SetFolder(const std::string& path) {
        panel_->folder->SetText(path);
        panel_->folder->SetTooltip(path);
    }

    void RefreshControls() {
        const bool idle = !job_.valid();
        panel_->rights->SetEnabled(idle);
        panel_->link->SetEnabled(idle);
        panel_->format->SetEnabled(idle);
        panel_->browse->SetEnabled(idle);
        panel_->inspect->SetEnabled(idle && available_);
        panel_->download->SetEnabled(idle && available_ && panel_->rights->IsChecked());
        panel_->cancel->SetEnabled(!idle);
    }

    void RefreshFormats() {
        std::vector<std::string> labels{"Авто • Лучшее видео со звуком"};
        for (const auto& option : choices_) labels.push_back(WideToUtf8(option.label));
        panel_->format->SetOptions(std::move(labels));
        panel_->format->SetSelectedIndex(0);
    }

    void Begin(bool inspect) {
        if (job_.valid() || !available_ || (!inspect && !panel_->rights->IsChecked())) return;
        const auto link = Utf8ToWide(panel_->link->GetValue());
        const auto dir = Utf8ToWide(panel_->folder->GetText());
        const int index = panel_->format->GetSelectedIndex();
        const Format format = index > 0 ? choices_.at(index - 1) : Format{};
        stop_ = false;
        inspecting_ = inspect;
        progress_ = 0;
        motion_ = {};
        panel_->progress->SetValue(0);
        message_ = inspect ? "Получаем список потоков…" : "Подключение…";
        try {
            job_ = std::async(std::launch::async, [this, inspect, link, dir, format] {
                if (inspect) return QueryFormats(link, choices_, stop_);
                return Download(
                    link, dir, stop_,
                    [this](int percent, std::wstring message) {
                        std::lock_guard guard(lock_);
                        progress_ = percent;
                        message_ = WideToUtf8(message);
                    },
                    format);
            });
        } catch (...) {
            Status("Не удалось запустить загрузку.");
        }
        RefreshControls();
    }

    void Tick(HWND parent) {
        if (visible_) PlaceBrowser(parent);
        if (job_.valid()) {
            {
                std::lock_guard guard(lock_);
                if (!stop_) Status(message_);
                const auto target = progress_ * .01f;
                if (motion_.to != target) motion_.Set(target, .15f);
            }
            if (job_.wait_for(0ms) == std::future_status::ready) {
                try {
                    Status(WideToUtf8(job_.get()));
                    if (progress_ == 100) motion_.Set(1.f);
                    if (inspecting_) RefreshFormats();
                } catch (...) {
                    Status("Не удалось обработать файл. Проверьте путь и доступность папки.");
                }
                RefreshControls();
            }
        }
        panel_->progress->SetValue(motion_.Update(.033f));
        panel_->TickTree(.033);
    }

    void PlaceBrowser(HWND parent) {
        const auto rect = panel_->preview;
        const float scale = GetDpiForWindow(parent) / 96.f;
        RECT pixels{LONG(rect.x * scale), LONG(rect.y * scale), LONG(rect.width * scale),
                    LONG(rect.height * scale)};
        if (EqualRect(&pixels, &last_)) return;
        browser_.Resize(pixels.left, pixels.top, pixels.right, pixels.bottom);
        last_ = pixels;
    }

    void ShowPreview(HWND parent) {
        const auto link = WatchUrl(Utf8ToWide(panel_->link->GetValue()));
        if (link.empty()) {
            Status("Нужна HTTPS-ссылка YouTube на одно видео.");
            return;
        }
        if (browser_.HasBrowser()) {
            browser_.LoadUrl(link);
            browser_.Show(true);
        } else if (!browser_.Create(parent, 0, 0, 1, 1, link)) {
            Status("Не удалось открыть Chromium. Проверьте файлы CEF.");
            return;
        }
        last_ = {};
        PlaceBrowser(parent);
        visible_ = true;
        panel_->hint->SetVisible(false);
        panel_->hide->SetEnabled(true);
    }

    void HidePreview() {
        if (!visible_) return;
        browser_.LoadUrl("about:blank");
        browser_.Show(false);
        visible_ = false;
        panel_->hint->SetVisible(true);
        panel_->hide->SetEnabled(false);
    }

    std::shared_ptr<Panel> panel_ = std::make_shared<Panel>();
    Cef::CefHost browser_;
    RECT last_{};
    bool visible_ = false;
    bool dark_ = true;
    bool inspecting_ = false;
    const bool available_ = HasDownloader();
    UI::Motion::Tween motion_;
    std::atomic_bool stop_{false};
    std::mutex lock_;
    std::string message_;
    int progress_ = 0;
    std::vector<Format> choices_;
    std::future<std::wstring> job_;
};

int CheckBrowser(HWND hwnd) {
    Cef::CefHost browser;
    auto ready = std::make_shared<std::atomic_bool>(false);
    Cef::HostEvents events;
    events.on_title = [ready](const std::string& title) {
        if (title == "YT-local-check") *ready = true;
    };
    if (!browser.Create(hwnd, 0, 0, 320, 180,
                        "data:text/html,%3Ctitle%3EYT-local-check%3C/title%3E",
                        std::move(events)))
        return 16;
    const auto deadline = std::chrono::steady_clock::now() + 10s;
    while (!ready->load() && std::chrono::steady_clock::now() < deadline) {
        MSG next{};
        while (PeekMessageW(&next, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&next);
        std::this_thread::sleep_for(20ms);
    }
    browser.Close();
    return ready->load() ? 0 : 17;
}

int Run(bool check) {
    auto& app = UI::Core::Application::Instance();
    app.SetRenderWorkerCount(0);
    if (!app.Initialize()) return 11;
    app.SetAppName("YTDownloader");
    wchar_t path[32768]{};
    GetModuleFileNameW(nullptr, path, 32768);
    Cef::RuntimeOptions options;
    options.subprocess_path = Helper::Path::ToUtf8(std::filesystem::path(path));
    Cef::Initialize(options);
    int result = 12;
    {
        Controller controller;
        UI::Core::Window window;
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        const int dpi = GetDpiForSystem();
        const int width = std::clamp(MulDiv(work.right - work.left, 96, dpi) - 32, 790, 1160);
        const int height = std::clamp(MulDiv(work.bottom - work.top, 96, dpi) - 48, 490, 640);
        if (window.Create("XER  /  YTDownloader", width, height)) {
            controller.Attach(window);
            if (check)
                result = CheckBrowser(window.GetHWND());
            else {
                window.Show();
                result = app.Run();
            }
        }
    }
    app.Shutdown();
    return result;
}
}  // namespace
}  // namespace XER::YouTube

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    const int code = XER::Cef::RunSubprocessIfAny(0, nullptr);
    if (code >= 0) return code;
    int argc = 0;
    auto argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    const bool check = argv && argc == 2 && std::wstring_view(argv[1]) == L"--cef-check";
    const bool test = argv && argc >= 2 && std::wstring_view(argv[1]) == L"--self-test";
    const bool snapshot = argv && argc == 2 && std::wstring_view(argv[1]) == L"--snapshot";
    const std::wstring fixture = test && argc >= 3 ? argv[2] : L"";
    LocalFree(argv);
    const auto hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    int result = 13;
    try {
        if (snapshot) {
            result = XER::YouTube::CheckPanel(true);
        } else if (test) {
            result = XER::YouTube::SelfTest(fixture);
            if (!result) result = XER::YouTube::CheckPanel();
        } else
            result = XER::YouTube::Run(check);
    } catch (...) {
        result = 14;
    }
    XER::Cef::Shutdown();
    if (SUCCEEDED(hr)) CoUninitialize();
    return result;
}
