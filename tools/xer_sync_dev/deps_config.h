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
    // post-install static archive merges: dep -> {target lib -> libs to merge in}
    // (e.g. libwebp: merge libsharpyuv objects into libwebp.a so legacy
    // find_library consumers that link only libwebp.a still resolve
    // SharpYuv* symbols).
    std::map<std::string, std::vector<std::string>> merge_static;
    // include subdirs of <prefix>/include safe to add to the compile
    // line (flat-layout roots like freetype2 — namespaced dirs like
    // flatbuffers would shadow system headers, e.g. flatbuffers/string.h)
    std::vector<std::string> include_subdirs;
    // per-dep extra compiler flags (SIMD-dispatch libraries like cryptopp
    // compile ISA-specific sources that need -mssse3/-maes even though the
    // code paths are runtime-gated)
    std::map<std::string, std::string> compile_flags;
    // per-dep extra linker flags (static transitive deps upstreams forget
    // to propagate — e.g. libjxl's bundled brotli uses zstd)
    std::map<std::string, std::string> link_flags;
    // per-dep extra ./configure args for the autotools driver
    std::map<std::string, std::string> autotools_args;
    // per-dep source exclusion substrings (matched against the
    // dep-relative forward-slash path during cmake-gen scanning)
    std::map<std::string, std::vector<std::string>> exclude_sources;
    // header-only tarball deps: dep -> name of the include tree
    // inside the extracted payload (e.g. boost -> "boost"); the
    // tree is copied verbatim into <prefix>/include and no
    // compilation is attempted
    std::map<std::string, std::string> header_copy;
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
