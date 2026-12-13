#include "deps_config.h"
#include <fstream>
#include <json/json.h>

namespace xer_sync_dev {

DepsConfig DepsConfig::Load(const fs::path& manifest_path,
                            const std::string& explicit_path) {
    DepsConfig cfg;
    std::vector<fs::path> cands;
    if (!explicit_path.empty()) cands.push_back(explicit_path);
    if (const char* e = std::getenv("XER_SYNC_DEV_CONFIG"))
        cands.push_back(e);
    cands.push_back(manifest_path.parent_path() / "deps-config.json");
    std::error_code ec;
    fs::path use;
    for (const auto& c : cands)
        if (fs::is_regular_file(c, ec)) { use = c; break; }
    if (use.empty()) return cfg;
    std::ifstream in(use);
    if (!in) return cfg;
    Json::Value root;
    Json::CharReaderBuilder rb;
    std::string errs;
    if (!Json::parseFromStream(rb, in, &root, &errs)) return cfg;
    cfg.loaded = true;
    if (root.isMember("configure_overrides"))
        for (const auto& k : root["configure_overrides"].getMemberNames())
            cfg.overrides[k] = root["configure_overrides"][k].asString();
    if (root.isMember("order_hints"))
        for (const auto& k : root["order_hints"].getMemberNames())
            for (const auto& v : root["order_hints"][k])
                cfg.order_hints[k].push_back(v.asString());
    if (root.isMember("autotools_args"))
        for (const auto& k : root["autotools_args"].getMemberNames())
            cfg.autotools_args[k] = root["autotools_args"][k].asString();
    if (root.isMember("link_flags"))
        for (const auto& k : root["link_flags"].getMemberNames())
            cfg.link_flags[k] = root["link_flags"][k].asString();
    if (root.isMember("compile_flags"))
        for (const auto& k : root["compile_flags"].getMemberNames())
            cfg.compile_flags[k] = root["compile_flags"][k].asString();
    if (root.isMember("include_subdirs"))
        for (const auto& v : root["include_subdirs"])
            cfg.include_subdirs.push_back(v.asString());
    if (root.isMember("exclude_sources"))
        for (const auto& k : root["exclude_sources"].getMemberNames())
            for (const auto& v : root["exclude_sources"][k])
                cfg.exclude_sources[k].push_back(v.asString());
    if (root.isMember("header_copy"))
        for (const auto& k : root["header_copy"].getMemberNames())
            cfg.header_copy[k] = root["header_copy"][k].asString();
    if (root.isMember("merge_static_libs"))
        for (const auto& k : root["merge_static_libs"].getMemberNames())
            for (const auto& v : root["merge_static_libs"][k])
                cfg.merge_static[k].push_back(v.asString());
    if (root.isMember("custom_build_deps"))
        for (const auto& k : root["custom_build_deps"].getMemberNames())
            cfg.custom_build.insert(k);
    return cfg;
}


std::map<std::string, std::string> DepsConfig::MergedOverrides() const {
    std::map<std::string, std::string> k;
    for (const auto& kv : overrides) k[kv.first] = kv.second;
    return k;
}

std::map<std::string, std::vector<std::string>> DepsConfig::MergedOrderHints() const {
    std::map<std::string, std::vector<std::string>> k;
    for (const auto& kv : order_hints) {
        auto& v = k[kv.first];
        for (const auto& x : kv.second)
            if (std::find(v.begin(), v.end(), x) == v.end()) v.push_back(x);
    }
    return k;
}

std::set<std::string> DepsConfig::MergedCustomBuild() const {
    std::set<std::string> k;
    for (const auto& x : custom_build) k.insert(x);
    return k;
}

DepsConfig LoadDepsConfig(const fs::path& manifest_path,
                          const std::string& explicit_path) {
    return DepsConfig::Load(manifest_path, explicit_path);
}

}  // namespace xer_sync_dev
