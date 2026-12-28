#include "download.h"

#include <windows.h>

#include <algorithm>
#include <cstdlib>
#include <json/json.h>
#include <fstream>
#include <string_view>

#include "content/video/video_info.h"
#include "helper/path_utils.h"
#include "helper/string_utils.h"
#include "url_import.h"

namespace XER::YouTube {
namespace {
namespace fs = std::filesystem;
namespace Import = VideoEditor::UrlImport;
namespace Path = Helper::Path;
using Helper::String::Utf8ToWide;
using Helper::String::WideToUtf8;

std::string VideoId(std::string_view url) {
    if (!url.starts_with("https://")) return {};
    url.remove_prefix(8);
    url = url.substr(0, url.find('#'));
    const auto slash = url.find('/');
    if (slash == url.npos) return {};
    const auto host = url.substr(0, slash);
    auto path = url.substr(slash + 1);
    std::string_view id;
    if (host == "youtu.be") {
        id = path.substr(0, path.find('?'));
    } else {
        if (host != "www.youtube.com" && host != "youtube.com" && host != "m.youtube.com")
            return {};
        if (path.starts_with("watch?")) {
            path.remove_prefix(6);
            while (!path.empty()) {
                const auto pos = path.find('&');
                const auto field = path.substr(0, pos);
                if (field.starts_with("v=")) {
                    if (!id.empty()) return {};
                    id = field.substr(2);
                    if (id.empty()) return {};
                }
                if (pos == path.npos) break;
                path.remove_prefix(pos + 1);
            }
        } else if (path.starts_with("shorts/") || path.starts_with("live/")) {
            path.remove_prefix(path.find('/') + 1);
            id = path.substr(0, path.find('?'));
        }
    }
    constexpr auto allowed = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    if (id.size() != 11 || id.find_first_not_of(allowed) != id.npos) return {};
    return std::string(id);
}

// Each transaction owns one freshly created directory on the destination volume.
class Staging {
   public:
    explicit Staging(const fs::path& folder)
        : dir(folder / (L".xer-yt-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
                        std::to_wstring(GetTickCount64()))),
          created(fs::create_directory(dir)) {}

    Staging(const Staging&) = delete;
    ~Staging() {
        std::error_code ec;
        if (created) fs::remove_all(dir, ec);
    }
    const fs::path dir;
    const bool created;
};

bool Publish(const fs::path& file, const fs::path& target, const std::atomic_bool& cancel) {
    return !cancel && MoveFileW(file.c_str(), target.c_str());
}

bool IsVideo(const fs::path& file) {
    Content::Video::VideoInfo info;
    return Content::Video::ProbeVideo(Path::ToUtf8(file), &info) && info.valid &&
           info.width > 0 && info.height > 0;
}

fs::path DownloaderPath() {
    wchar_t name[32768]{};
    GetModuleFileNameW(nullptr, name, 32768);
    const fs::path bin = fs::path(name).parent_path();
    for (const auto& folder : {bin, Path::FromUtf8(XER_YT_PREFIX_BIN)}) {
        const auto exe = folder / "yt-dlp.exe";
        std::error_code ec;
        if (fs::is_regular_file(exe, ec)) return exe;
    }
    return Path::FromUtf8(Import::FindYtDlp());
}

struct Handle {
    HANDLE value = nullptr;
    explicit Handle(HANDLE h = nullptr) : value(h) {}
    Handle(const Handle&) = delete;
    ~Handle() {
        if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value);
    }
};

// No shell, user configuration, cookies or caller-supplied paths in the argument list.
// Use a job per operation so cancellation terminates the muxer as well.
bool RunTool(const fs::path& folder, const std::wstring& options, const std::string& url,
             const std::atomic_bool& cancel, std::string& output,
             const Progress& progress = {}) {
    const auto exe = DownloaderPath();
    auto command = L"\"" + exe.wstring() +
                   L"\" --ignore-config --no-playlist --no-warnings --socket-timeout 20 " +
                   options + L" -- " + Utf8ToWide(url);

    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    Handle reader, writer;
    if (!CreatePipe(&reader.value, &writer.value, &sa, 0) ||
        !SetHandleInformation(reader.value, HANDLE_FLAG_INHERIT, 0))
        return false;
    Handle sink(CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE,
                            FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0,
                            nullptr));
    if (sink.value == INVALID_HANDLE_VALUE) return false;
    Handle job(CreateJobObjectW(nullptr, nullptr));
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(job.value, JobObjectExtendedLimitInformation, &limits,
                                 sizeof(limits)))
        return false;
    STARTUPINFOW startup{sizeof(startup)};
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = startup.hStdError = sink.value;
    startup.hStdOutput = writer.value;
    PROCESS_INFORMATION pi{};
    if (cancel || !CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, TRUE,
                                  CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, folder.c_str(),
                                  &startup, &pi))
        return false;
    Handle process(pi.hProcess);
    Handle thread(pi.hThread);
    if (!AssignProcessToJobObject(job.value, process.value) ||
        ResumeThread(thread.value) == static_cast<DWORD>(-1)) {
        TerminateProcess(process.value, 1);
        return false;
    }
    bool exited = false;
    while (!cancel) {
        DWORD available = 0;
        if (!PeekNamedPipe(reader.value, nullptr, 0, nullptr, &available, nullptr))
            return false;
        if (available) {
            char buffer[8192];
            DWORD bytes = 0;
            if (!ReadFile(reader.value, buffer, std::min<DWORD>(sizeof(buffer), available),
                          &bytes, nullptr))
                return false;
            output.append(buffer, bytes);
            if (output.size() > 16 * 1024 * 1024) return false;
            if (progress) {
                const auto mark = output.rfind("[download]");
                if (mark != output.npos) {
                    char* end = nullptr;
                    const double value = std::strtod(output.c_str() + mark + 10, &end);
                    if (*end == '%' && value >= 0 && value <= 100) {
                        const auto percent = static_cast<int>(value);
                        progress(std::min(percent, 97),
                                 L"Загрузка потока   " + std::to_wstring(percent) + L"%");
                    }
                }
                if (output.size() > 4096) output.erase(0, output.size() - 512);
            }
        } else if (exited) {
            DWORD code = 1;
            return GetExitCodeProcess(process.value, &code) && code == 0;
        } else {
            const DWORD wait = WaitForSingleObject(process.value, 50);
            if (wait == WAIT_FAILED) return false;
            exited = wait == WAIT_OBJECT_0;
        }
    }
    TerminateJobObject(job.value, 1);
    WaitForSingleObject(process.value, 3000);
    return false;
}

std::vector<Format> ParseFormats(const std::string& data) {
    Json::Value entries;
    Json::CharReaderBuilder builder;
    std::unique_ptr<Json::CharReader> parser(builder.newCharReader());
    if (!parser->parse(data.data(), data.data() + data.size(), &entries, nullptr) ||
        !entries.isArray())
        return {};
    std::vector<Format> choices;
    for (const auto& entry : entries) {
        if (!entry.isObject() || !entry["format_id"].isString() || !entry["height"].isUInt() ||
            !entry["width"].isUInt() || !entry["vcodec"].isString() ||
            entry["vcodec"].asString() == "none" ||
            (!entry["has_drm"].isNull() && entry["has_drm"] != false))
            continue;
        const auto id = entry["format_id"].asString();
        const auto ext = entry["ext"].asString();
        if (id.empty() || id.size() > 32 || id.find_first_not_of("0123456789-") != id.npos ||
            (ext != "webm" && ext != "mp4"))
            continue;
        auto label = Utf8ToWide(ext) + L"   " + std::to_wstring(entry["width"].asUInt()) +
                     L"×" + std::to_wstring(entry["height"].asUInt());
        if (entry["fps"].isNumeric())
            label += L"   " + std::to_wstring(entry["fps"].asInt()) + L" fps";
        label += L"   " + Utf8ToWide(entry["vcodec"].asString()) + L"   ";
        const bool muxed = entry["acodec"].isString() && entry["acodec"].asString() != "none";
        const auto selector = Utf8ToWide(id);
        choices.push_back({selector, label + (muxed ? Utf8ToWide(entry["acodec"].asString())
                                                    : L"без звука")});
        if (!muxed) {
            const auto audio = ext == "mp4" ? L"+ba[ext=m4a]" : L"+ba[ext=webm]";
            const auto audioExt = ext == "mp4" ? "m4a" : "webm";
            for (const auto& track : entries) {
                if (track.isObject() && track["ext"] == audioExt && track["vcodec"] == "none" &&
                    track["acodec"].isString() && track["acodec"] != "none" &&
                    (track["has_drm"].isNull() || track["has_drm"] == false)) {
                    choices.push_back({selector + audio, label + L"+ аудио"});
                    break;
                }
            }
        }
    }
    std::reverse(choices.begin(), choices.end());
    return choices;
}
}  // namespace

bool HasDownloader() { return DownloaderPath().extension() == L".exe"; }

std::string WatchUrl(const std::wstring& link) {
    const auto id = VideoId(WideToUtf8(link));
    return id.empty() ? "" : "https://www.youtube.com/watch?v=" + id;
}

std::wstring QueryFormats(const std::wstring& link, std::vector<Format>& formats,
                          const std::atomic_bool& cancel) {
    const auto url = WatchUrl(link);
    if (url.empty()) return L"Нужна HTTPS-ссылка YouTube на одно видео.";
    Staging stage(fs::temp_directory_path());
    std::string data;
    if (!stage.created || !HasDownloader() ||
        !RunTool(stage.dir, L"--simulate --print \"%(formats)j\"", url, cancel, data)) {
        return cancel ? L"Поиск отменён."
                      : L"Не удалось получить форматы. Проверьте доступность видео и версию "
                        L"yt-dlp.";
    }
    formats = ParseFormats(data);
    return formats.empty() ? L"Нет доступных видеопотоков." : L"Выберите формат в списке.";
}

std::wstring Download(const std::wstring& url, const fs::path& folder,
                      const std::atomic_bool& cancel, const Progress& progress,
                      const Format& format) {
    const auto id = VideoId(WideToUtf8(url));
    if (id.empty()) return L"Нужна HTTPS-ссылка YouTube на одно видео.";
    if (!HasDownloader()) return L"Установите yt-dlp.exe в PATH и перезапустите программу.";
    if (!folder.is_absolute() || !fs::is_directory(folder))
        return L"Выберите существующую папку.";

    Staging stage(folder);
    if (!stage.created) return L"Не удалось создать временную папку.";
    const auto selector = format.selector.empty() ? L"bv*+ba/b" : format.selector;
    auto options =
        L"--newline --progress --no-simulate -o \"video.%(ext)s\" -f \"" + selector + L"\"";
    const auto ffmpeg = Path::FromUtf8(XER_YT_PREFIX_BIN) / "ffmpeg.exe";
    if (fs::is_regular_file(ffmpeg))
        options += L" --ffmpeg-location \"" + ffmpeg.wstring() + L"\"";
    std::string output;
    if (!RunTool(stage.dir, options, WatchUrl(url), cancel, output, progress))
        return cancel ? L"Загрузка отменена."
                      : L"Ошибка yt-dlp. Проверьте доступность формата и FFmpeg.";

    progress(98, L"Проверяем видеопоток…");
    fs::path file;
    for (const auto& entry : fs::directory_iterator(stage.dir)) {
        if (entry.path().stem() == L"video" && !entry.is_symlink() && entry.is_regular_file())
            file = entry.path();
    }
    if (file.empty() || !IsVideo(file)) return L"Не удалось подтвердить наличие видеопотока.";
    const auto ext = file.extension();
    if (ext != L".mp4" && ext != L".webm" && ext != L".mkv" && ext != L".mov")
        return L"Неподдерживаемый контейнер.";
    const auto target = folder / (L"YouTube-" + Utf8ToWide(id) + ext.wstring());
    if (!Publish(file, target, cancel)) {
        if (cancel) return L"Загрузка отменена.";
        if (fs::exists(target)) return L"Файл уже существует. Выберите другую папку.";
        return L"Ошибка сохранения. Проверьте права доступа к папке.";
    }
    progress(100, L"Готово");
    return L"Сохранено в " + target.wstring();
}

int SelfTest(const fs::path& fixture) {
    for (auto url : {"https://youtu.be/Ab_123-4567?si=x",
                     "https://www.youtube.com/watch?t=2&v=Ab_123-4567&list=unused",
                     "https://m.youtube.com/shorts/Ab_123-4567#x",
                     "https://youtube.com/live/Ab_123-4567"}) {
        if (VideoId(url) != "Ab_123-4567") return 1;
    }
    for (auto url : {"file:///video", "https://youtube.com@other.com/watch?v=Ab_123-4567",
                     "https://youtu.be/Ab_123/4567", "https://youtu.be/a",
                     "https://youtube.com/watch?v=Ab_123-4567&v=bad",
                     "https://www.youtube.com/playlist?list=Ab_123-4567"}) {
        if (!VideoId(url).empty()) return 2;
    }
    if (!Import::IsPlatformUrl("https://www.youtube.com/watch?v=Ab_123-4567")) return 3;
    auto choices = ParseFormats(R"([
        {"format_id":"18","ext":"mp4","width":640,"height":360,"vcodec":"avc1","acodec":"aac"},
        {"format_id":"136","ext":"mp4","width":1280,"height":720,"vcodec":"avc1","acodec":"none"},
        {"format_id":"140","ext":"m4a","vcodec":"none","acodec":"aac"},
        {"format_id":"137","ext":"mp4","width":1920,"height":1080,"vcodec":"avc1","has_drm":true}
    ])");
    if (choices.size() != 3 || choices[0].selector != L"136+ba[ext=m4a]" ||
        choices[1].selector != L"136" || choices[2].selector != L"18")
        return 15;
    Staging scratch(fs::temp_directory_path());
    if (!scratch.created) return 4;
    const auto source = scratch.dir / "source.mp4";
    const auto target = scratch.dir / "target.mp4";
    if (fixture.empty()) {
        std::ofstream(source, std::ios::binary) << "invalid";
        if (IsVideo(source)) return 5;
    } else {
        fs::copy_file(fixture, source);
        if (!IsVideo(source)) return 6;
    }
    std::atomic_bool cancel{true};
    if (Publish(source, target, cancel) || fs::exists(target)) return 7;
    cancel = false;
    if (!Publish(source, target, cancel)) return 8;
    std::ofstream(source, std::ios::binary) << "other";
    if (Publish(source, target, cancel)) return 9;
    return 0;
}
}  // namespace XER::YouTube
