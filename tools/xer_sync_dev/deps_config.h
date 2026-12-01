#pragma once
// DepsConfig — external library build configuration loaded from
// XERCompany/XERSyncDevRaw (deps-config.json). The tool carries no
// per-library knowledge: overrides, ordering hints and custom-build
// classification all come from the registry data.
#include <map>
#include <set>
#include <string>
#include <vector>
#include "common.h"

namespace xer_sync_dev {

class DepsConfig {
public:
    std::map<std::string, std::string> overrides;
    std::map<std::string, std::vector<std::string>> order_hints;
    std::set<std::string> custom_build;
    bool loaded = false;

    // Resolution order: explicit --deps-config flag, then
    // $XER_SYNC_DEV_CONFIG, then deps-config.json next to the manifest.
    static DepsConfig Load(const fs::path& manifest_path,
                           const std::string& explicit_path);

    std::map<std::string, std::string> MergedOverrides() const;
    std::map<std::string, std::vector<std::string>> MergedOrderHints() const;
    std::set<std::string> MergedCustomBuild() const;
};

// Legacy free-function shims (kept for the remaining call sites).
DepsConfig LoadDepsConfig(const fs::path& manifest_path,
                          const std::string& explicit_path);

}  // namespace xer_sync_dev
