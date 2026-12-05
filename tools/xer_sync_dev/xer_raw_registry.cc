#include "xer_raw_registry.h"
#include <fstream>
#include "common.h"
#include "process_util.h"

namespace xer_sync_dev {

bool XerRawRegistry::Fetch(const std::string& name, XerRaw* out) {
    const std::string cache = (fs::temp_directory_path() / ("xerraw-cache-" + name + ".txt")).generic_string();
    std::error_code ec;
    // The registry is the live source of truth — cache entries expire
    // after an hour so edited XERRaw files propagate.
    bool stale = true;
    if (fs::is_regular_file(cache, ec)) {
        const auto mt = fs::last_write_time(cache, ec);
        if (!ec) {
            const auto as_sys = std::chrono::time_point_cast<
                std::chrono::system_clock::duration>(
                mt - fs::file_time_type::clock::now() +
                std::chrono::system_clock::now());
            stale = (std::chrono::system_clock::now() - as_sys) >
                    std::chrono::hours(24);
        }
    }
    if (stale) {
        const std::string raw_url =
            "https://raw.githubusercontent.com/XERCompany/XERSyncDevRaw/"
            "main/libraries/" + name + "/XERRaw.txt";
        std::string err;
        DownloadOptions dl;
        if (!HttpDownload(raw_url, cache, &err, dl)) {
            // Negative cache: a library absent from the registry (junk or
            // unknown dep names inside chromium BUILD.gn graphs) must not
            // cost a network round-trip on every recursive FindDeps pass.
            std::ofstream neg(cache, std::ios::binary | std::ios::trunc);
            return false;
        }
    }
    std::ifstream in(cache);
    if (!in) return false;
    const std::string body((std::istreambuf_iterator<char>(in)),
                           std::istreambuf_iterator<char>());
    auto field = [&](const std::string& key) -> std::string {
        const std::string tag = "\"" + key + "\"";
        size_t p = body.find(tag);
        if (p == std::string::npos) return "";
        p = body.find("->", p + tag.size());
        if (p == std::string::npos) return "";
        p = body.find('"', p + 2);
        if (p == std::string::npos) return "";
        size_t e = body.find('"', p + 1);
        if (e == std::string::npos) return "";
        return body.substr(p + 1, e - p - 1);
    };
    out->target = field("target");
    out->mode = field("mode");
    out->url = field("github_url");
    if (out->url.empty()) out->url = field("url");
    out->deps.clear();
    size_t dp = body.find("\"deps\"");
    if (dp != std::string::npos) {
        size_t ob = body.find('{', dp);
        size_t cb = body.find('}', dp);
        if (ob != std::string::npos && cb != std::string::npos && cb > ob) {
            const std::string inside = body.substr(ob + 1, cb - ob - 1);
            for (size_t q = inside.find('"'); q != std::string::npos;
                 q = inside.find('"', q)) {
                size_t qe = inside.find('"', q + 1);
                if (qe == std::string::npos) break;
                out->deps.push_back(inside.substr(q + 1, qe - q - 1));
                q = qe + 1;
            }
        }
    }
    out->build_driver = field("build_driver");
    out->chromium_path = field("chromium_path");
    // reuse the list parser for "defines"
    {
        size_t dp2 = body.find("\"defines\"");
        if (dp2 != std::string::npos) {
            size_t ob = body.find('{', dp2);
            size_t cb = body.find('}', dp2);
            if (ob != std::string::npos && cb != std::string::npos && cb > ob) {
                const std::string inside = body.substr(ob + 1, cb - ob - 1);
                for (size_t q = inside.find('"'); q != std::string::npos;
                     q = inside.find('"', q)) {
                    size_t qe = inside.find('"', q + 1);
                    if (qe == std::string::npos) break;
                    out->defines.push_back(inside.substr(q + 1, qe - q - 1));
                    q = qe + 1;
                }
            }
        }
    }
    out->ok = !out->mode.empty();
    return out->ok;
}

bool Target::Load(const std::string& n) {
    name = n;
    return XerRawRegistry::Fetch(n, &raw);
}

void Target::FindDeps(const std::string& name,
                      std::vector<std::string>* out,
                      std::set<std::string>* visiting) {
    if (!visiting->insert(name).second) return;  // cycle or already emitted
    Target t;
    if (!t.Load(name)) { visiting->erase(name); return; }
    for (const auto& dep : t.raw.deps) {
        if (dep == name) continue;
        // recurse into deps that themselves carry deps — leaf or not,
        // the recursion terminates on empty dep lists
        FindDeps(dep, out, visiting);
    }
    out->push_back(name);
}

std::vector<std::string> Target::Closure(const std::vector<std::string>& seeds) {
    std::vector<std::string> out;
    std::set<std::string> visiting;
    for (const auto& s : seeds) FindDeps(s, &out, &visiting);
    // dedupe keeping first occurrence (deps-first order preserved)
    std::vector<std::string> uniq;
    std::set<std::string> seen;
    for (const auto& n : out)
        if (seen.insert(n).second) uniq.push_back(n);
    return uniq;
}

bool FetchXerRaw(const std::string& name, XerRaw* out) {
    return XerRawRegistry::Fetch(name, out);
}

}  // namespace xer_sync_dev
