#pragma once

#include <atomic>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace XER::YouTube {
using Progress = std::function<void(int, std::wstring)>;

struct Format {
    std::wstring selector;
    std::wstring label;
};
std::string WatchUrl(const std::wstring& link);
bool HasDownloader();
std::wstring QueryFormats(const std::wstring& link, std::vector<Format>& formats,
                          const std::atomic_bool& cancel);
std::wstring Download(const std::wstring& url, const std::filesystem::path& folder,
                      const std::atomic_bool& cancel, const Progress& progress,
                      const Format& format);
int SelfTest(const std::filesystem::path& fixture);
}  // namespace XER::YouTube
