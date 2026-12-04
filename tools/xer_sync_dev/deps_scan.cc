// deps_scan — see deps_scan.h. analysis_source_file is executed as a
// process per sampled source file; its JSON stdout is parsed with
// jsoncpp (already a xer_sync_dev dependency).
#include "deps_scan.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <set>
#include <sstream>
#include <fstream>

#include <json/json.h>

#include "process_util.h"
#include "xer_raw_registry.h"

namespace fs = std::filesystem;

namespace xer_sync_dev {

namespace {

// include path prefix -> registry library name. Ordered longest-first;
// every candidate is verified against the registry before use, so
// entries for libs that do not exist are harmless.
const std::pair<const char*, const char*> kPrefixMap[] = {
    {"third_party/blink", "chromium-blink"},
    {"third_party/webrtc", "chromium-webrtc"},
    {"third_party/skia", "chromium-skia"},
    {"third_party/angle", "chromium-angle"},
    {"third_party/v8", "v8"},
    {"base", "chromium-base"},
    {"media", "chromium-media"},
    {"net", "chromium-net"},
    {"ui", "chromium-ui"},
    {"cc", "chromium-cc"},
    {"gpu", "chromium-gpu"},
    {"mojo", "chromium-mojo"},
    {"services", "chromium-services"},
    {"components", "chromium-components"},
    {"content", "chromium-content"},
    {"chrome", "chromium-chrome"},
    {"skia", "chromium-skia"},
    {"v8", "v8"},
};

std::string StripQuotes(const std::string& s) {
    if (s.size() >= 2 && (s.front() == '"' || s.front() == '<')) {
        std::string out = s.substr(1);
        if (!out.empty() && (out.back() == '"' || out.back() == '>'))
            out.pop_back();
        return out;
    }
    return s;
}

// Maps one include path to a registry library, or "" when the prefix is
// unknown / the candidate is absent from the registry.
std::string MapIncludeToLibrary(const std::string& include,
                                const std::string& self) {
    for (const auto& [prefix, lib] : kPrefixMap) {
        std::string p = prefix;
        if (include == p || include.rfind(p + "/", 0) == 0) {
            if (lib == self) return "";  // never depend on ourselves
            XerRaw probe;
            if (XerRawRegistry::Fetch(lib, &probe) && probe.ok)
                return lib;
            return "";
        }
    }
    return "";
}

void CollectSources(const fs::path& root, int max_files,
                    std::vector<std::string>* out) {
    std::error_code ec;
    if (!fs::exists(root, ec)) return;
    for (auto it = fs::recursive_directory_iterator(root, ec);
         it != fs::recursive_directory_iterator() && !ec; ++it) {
        if (static_cast<int>(out->size()) >= max_files) return;
        if (!it->is_regular_file(ec)) continue;
        const std::string ext = it->path().extension().string();
        if (ext == ".cc" || ext == ".cpp") {
            // prefer implementation files; they carry the real includes
            out->insert(out->begin(), it->path().string());
        } else if (ext == ".h") {
            out->push_back(it->path().string());
        }
    }
}

}  // namespace

std::string FindAnalysisSourceFile() {
    if (const char* env = std::getenv("XER_ASF_PATH"))
        if (fs::exists(env)) return env;
    const char* candidates[] = {
        "/tmp/asf_clean",
        "/tmp/asfbuild/asf",
        "analysis_source_file",
        "./analysis_source_file",
    };
    for (const char* c : candidates) {
        ProcResult r = RunProcess(std::string("\"") + c + "\" /Help", false);
        if (r.ran && r.exit_code == 0) return c;
    }
    // PATH probe
    ProcResult r = RunProcess("analysis_source_file /Help", false);
    if (r.ran && r.exit_code == 0) return "analysis_source_file";
    return "";
}

DepsScanResult ScanLibraryDeps(const std::string& library,
                               const std::string& source_root,
                               const DepsScanOptions& opt) {
    DepsScanResult result;

    std::string asf = opt.asf_binary.empty() ? FindAnalysisSourceFile()
                                             : opt.asf_binary;
    if (asf.empty()) {
        result.error = "analysis_source_file binary not found "
                       "(set XER_ASF_PATH or build tools/analysis_source_file)";
        return result;
    }

    std::vector<std::string> sources;
    CollectSources(source_root, opt.max_files, &sources);
    if (sources.empty()) {
        result.error = "no sources under " + source_root;
        return result;
    }

    // chromium-style includes are root-relative ("base/...",
    // "third_party/blink/...") — detect the src root by walking up from
    // source_root until a directory containing third_party appears, and
    // pass it as -I to the analyzer.
    std::string include_flags;
    {
        fs::path dir = fs::path(source_root);
        std::error_code ec;
        for (int up = 0; up < 8 && dir.has_parent_path(); ++up, dir = dir.parent_path()) {
            if (fs::exists(dir / "third_party", ec)) {
                include_flags = " -I" + ShellQuote(dir.string());
                break;
            }
        }
        include_flags += " -I" + ShellQuote(source_root);
    }

    std::set<std::string> includes, deps;
    int analyzed = 0;
    for (const auto& src : sources) {
        std::string cmd = ShellQuote(asf) + " /Input " + ShellQuote(src) +
                          " /Compact /Quiet" + include_flags;
        ProcResult r = RunProcess(cmd, false, 30000);
        if (!r.ran || r.output.empty()) continue;
        const size_t json_start = r.output.find('{');
        if (json_start == std::string::npos) continue;
        Json::Value root;
        Json::CharReaderBuilder rb;
        std::istringstream in(r.output.substr(json_start));
        std::string errs;
        if (!Json::parseFromStream(rb, in, &root, &errs)) continue;
        ++analyzed;
        for (const auto& file : root["files"]) {
            for (const auto& inc : file["includes"]) {
                std::string name =
                    StripQuotes(inc.get("name", "").asString());
                if (name.empty()) continue;
                includes.insert(name);
                std::string lib = MapIncludeToLibrary(name, library);
                if (!lib.empty()) deps.insert(lib);
            }
        }
    }

    result.ran = analyzed > 0;
    if (!result.ran) {
        result.error = "analysis_source_file produced no usable output";
        return result;
    }
    result.includes.assign(includes.begin(), includes.end());
    result.deps.assign(deps.begin(), deps.end());
    if (opt.verbose) {
        printf("[deps-scan]: analyzed %d/%zu sources of %s — %zu includes, "
               "%zu deps\n",
               analyzed, sources.size(), library.c_str(), includes.size(),
               deps.size());
    }
    return result;
}

}  // namespace xer_sync_dev

namespace xer_sync_dev {

// xer_sync_dev deps-scan <library> <source_root> [--max-files N] [--verbose]
// Runs analysis_source_file as a child process over the library sources
// and prints the derived registry dependency list (one per line after a
// header) — pipe-friendly, and used by install to enrich chromium deps.
int CmdDepsScan(const std::string& library, const std::string& source_root,
                const DepsScanOptions& scan_opt) {
    DepsScanResult r = ScanLibraryDeps(library, source_root, scan_opt);
    if (!r.ran) {
        std::fprintf(stderr, "deps-scan: %s\n", r.error.c_str());
        return 1;
    }
    std::printf("[deps-scan]: %s — %zu includes scanned\n", library.c_str(),
                r.includes.size());
    std::printf("deps:\n");
    for (const auto& d : r.deps) std::printf("  %s\n", d.c_str());
    if (r.deps.empty())
        std::printf("  (none mapped — includes stay inside the library)\n");
    return 0;
}

}  // namespace xer_sync_dev

namespace xer_sync_dev {

namespace {

enum PlatformBits { kWin = 1, kLinux = 2, kApple = 4 };

int ClassifyFile(const std::vector<std::string>& includes,
                 const std::vector<std::string>& defines) {
    int bits = 0;
    auto scan = [&](const std::string& tok) {
        std::string t = tok;
        for (auto& c : t) c = static_cast<char>(tolower(c));
        if (t.find("windows.h") != std::string::npos ||
            t.find("_win32") != std::string::npos ||
            t.find("winapi") != std::string::npos ||
            t.find("winsock") != std::string::npos ||
            t.find("d3d") != std::string::npos ||
            t.find("winuser") != std::string::npos ||
            t.find("windowsx") != std::string::npos)
            bits |= kWin;
        if (t.find("linux/") != std::string::npos ||
            t.find("sys/epoll") != std::string::npos ||
            t.find("x11") != std::string::npos ||
            t.find("glib") != std::string::npos ||
            t.find("_gnu_source") != std::string::npos)
            bits |= kLinux;
        if (t.find("targetconditionals") != std::string::npos ||
            t.find("corefoundation") != std::string::npos ||
            t.find("mach/") != std::string::npos ||
            t.find("objc") != std::string::npos ||
            t.find("appkit") != std::string::npos ||
            t.find("darwin") != std::string::npos)
            bits |= kApple;
    };
    for (const auto& i : includes) scan(i);
    for (const auto& d : defines) scan(d);
    return bits;
}

}  // namespace

PlatformScanResult ScanLibraryPlatforms(const std::string& library,
                                        const std::string& source_root,
                                        int max_files,
                                        const std::string& asf_binary) {
    PlatformScanResult result;
    std::string asf = asf_binary.empty() ? FindAnalysisSourceFile()
                                         : asf_binary;
    if (asf.empty()) {
        result.error = "analysis_source_file binary not found";
        return result;
    }
    std::vector<std::string> sources;
    CollectSources(source_root, max_files, &sources);
    if (sources.empty()) {
        result.error = "no sources under " + source_root;
        return result;
    }
    std::error_code ec;
    int analyzed = 0;
    for (const auto& src : sources) {
        std::string cmd = ShellQuote(asf) + " /Input " + ShellQuote(src) +
                          " /Compact /Quiet";
        ProcResult r = RunProcess(cmd, false, 30000);
        const size_t js = r.output.find('{');
        if (!r.ran || js == std::string::npos) continue;
        Json::Value root;
        Json::CharReaderBuilder rb;
        std::istringstream in(r.output.substr(js));
        std::string errs;
        if (!Json::parseFromStream(rb, in, &root, &errs)) continue;
        ++analyzed;
        std::vector<std::string> incs, defs;
        for (const auto& file : root["files"]) {
            for (const auto& inc : file["includes"])
                incs.push_back(inc.get("name", "").asString());
            for (const auto& def : file["defines"])
                defs.push_back(def.get("name", "").asString());
        }
        result.total_includes += static_cast<int>(incs.size());
        // path relative to source_root for stable, portable output
        std::string rel = src;
        if (rel.rfind(source_root, 0) == 0)
            rel = rel.substr(source_root.size() +
                             (source_root.back() == '/' ? 0 : 1));
        const int bits = ClassifyFile(incs, defs);
        if (bits == 0) result.neutral_files.push_back(rel);
        if (bits & kWin) result.windows_files.push_back(rel);
        if (bits & kLinux) result.linux_files.push_back(rel);
        if (bits & kApple) result.apple_files.push_back(rel);
    }
    result.ran = analyzed > 0;
    result.total_files = analyzed;
    if (!result.ran) result.error = "no files analyzed";
    return result;
}

bool WritePlatformRules(const std::string& library,
                        const PlatformScanResult& scan,
                        const std::string& out_root, std::string* error) {
    struct P { const char* name; const std::vector<std::string>* files; };
    const std::pair<const char*, const std::vector<std::string>*> parts[] = {
        {"Windows", &scan.windows_files},
        {"Linux", &scan.linux_files},
        {"Apple", &scan.apple_files},
    };
    std::error_code ec;
    for (const auto& [pname, files] : parts) {
        fs::path dir = fs::path(out_root) / "libraries" / library /
                       "CmakeGEN" / "platform" / pname;
        fs::create_directories(dir, ec);
        if (ec) {
            if (error) *error = ec.message();
            return false;
        }
        Json::Value doc;
        doc["library"] = library;
        doc["platform"] = pname;
        doc["total_files_analyzed"] = scan.total_files;
        doc["total_includes"] = scan.total_includes;
        Json::Value arr(Json::arrayValue);
        for (const auto& f : *files) arr.append(f);
        doc["files"] = arr;
        Json::StreamWriterBuilder wb;
        wb["indentation"] = "  ";
        std::ofstream out(dir / "AdditionalFiles.json", std::ios::binary);
        out << Json::writeString(wb, doc) << "\n";
    }
    return true;
}

int CmdPlatformScan(const std::string& library, const std::string& root,
                    const std::string& out_root, bool verbose) {
    PlatformScanResult r = ScanLibraryPlatforms(library, root, 100000);
    if (!r.ran) {
        std::fprintf(stderr, "platform-scan: %s\n", r.error.c_str());
        return 1;
    }
    std::printf("[platform-scan]: %s — %d files analyzed\n"
                "  windows: %zu  linux: %zu  apple: %zu  neutral: %zu\n",
                library.c_str(), r.total_files, r.windows_files.size(),
                r.linux_files.size(), r.apple_files.size(),
                r.neutral_files.size());
    if (!out_root.empty()) {
        std::string err;
        if (!WritePlatformRules(library, r, out_root, &err)) {
            std::fprintf(stderr, "write failed: %s\n", err.c_str());
            return 1;
        }
        std::printf("written: %s/libraries/%s/CmakeGEN/platform/*/"
                    "AdditionalFiles.json\n", out_root.c_str(),
                    library.c_str());
    }
    return 0;
}

}  // namespace xer_sync_dev
