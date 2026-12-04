#pragma once
// deps_scan — derives a library's dependency list by running the
// analysis_source_file clang analyzer as a child process over the
// library's own sources and mapping the discovered include paths onto
// other registry libraries.
#include <string>
#include <vector>

namespace xer_sync_dev {

struct DepsScanOptions {
    int max_files = 40;          // sample size (sources are huge)
    std::string asf_binary;      // explicit path; empty = auto-probe
    bool verbose = false;
};

struct DepsScanResult {
    bool ran = false;
    std::string error;
    std::vector<std::string> includes;   // raw include paths discovered
    std::vector<std::string> deps;       // registry library names mapped
};

// Scans sources under `source_root` (recursive .cc/.h sample) with the
// analysis_source_file process and maps include prefixes to registry
// libraries (chromium-base for base/..., chromium-blink for
// third_party/blink/..., and so on — each candidate verified against the
// XERSyncDevRaw registry).
DepsScanResult ScanLibraryDeps(const std::string& library,
                               const std::string& source_root,
                               const DepsScanOptions& opt = {});

// Locates the analysis_source_file binary: XER_ASF_PATH env, common
// build locations, PATH probe. Empty when not found.
std::string FindAnalysisSourceFile();

}  // namespace xer_sync_dev

namespace xer_sync_dev {
// CLI entry: deps-scan <library> <source_root>.
int CmdDepsScan(const std::string& library, const std::string& source_root,
                const DepsScanOptions& scan_opt);
}

namespace xer_sync_dev {

// Per-file platform classification result of a full-library ASF scan.
struct PlatformScanResult {
    bool ran = false;
    std::string error;
    int total_files = 0;
    std::vector<std::string> windows_files;
    std::vector<std::string> linux_files;
    std::vector<std::string> apple_files;
    std::vector<std::string> neutral_files;
    int total_includes = 0;
};

// Runs analysis_source_file on EVERY source file of the library and
// classifies each file by platform markers found in its includes and
// preprocessor defines:
//   Windows — windows.h / _WIN32 / WINAPI / d3d* / winsock
//   Linux   — linux/ / sys/epoll / X11 / glib / _GNU_SOURCE
//   Apple   — TargetConditionals / CoreFoundation / mach/ / objc / darwin
// Files with several markers land in every matching list; files with
// none are neutral (portable).
PlatformScanResult ScanLibraryPlatforms(const std::string& library,
                                        const std::string& source_root,
                                        int max_files,
                                        const std::string& asf_binary = "");

// Writes libraries/<lib>/CmakeGEN/platform/<Windows|Linux|Apple>/
// AdditionalFiles.json files into out_root following the XERSyncDevRaw
// layout — ready to commit to the registry.
bool WritePlatformRules(const std::string& library,
                        const PlatformScanResult& scan,
                        const std::string& out_root, std::string* error);

// CLI: platform-scan --dep <lib> <source_root> [--out <registry_root>]
int CmdPlatformScan(const std::string& library, const std::string& root,
                    const std::string& out_root, bool verbose);

}  // namespace xer_sync_dev
