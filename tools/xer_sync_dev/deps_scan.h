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
