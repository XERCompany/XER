#include "file_scanner.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>

namespace fs = std::filesystem;

namespace asf {
namespace {

bool IsSourceFile(const fs::path& p) {
    const std::string e = p.extension().string();
    return e == ".cc" || e == ".cpp" || e == ".cxx" || e == ".c++" || e == ".c";
}
bool IsHeaderFile(const fs::path& p) {
    const std::string e = p.extension().string();
    return e == ".h" || e == ".hh" || e == ".hpp" || e == ".hxx";
}
std::string ReadFile(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

}  // namespace

size_t CollectInputFiles(const AnalysisOptions& options,
                         std::vector<FileSourceMap>* out,
                         std::string* error_out) {
    std::error_code ec;
    auto push_file = [&](const fs::path& p, bool scanned) {
        if (options.max_files && out->size() >= options.max_files) return;
        FileSourceMap m;
        m.path = p.string();
        m.content = ReadFile(p);
        m.from_folder_scan = scanned;
        out->push_back(std::move(m));
    };
    for (const auto& in : options.inputs) {
        fs::path p = fs::absolute(in, ec);
        if (!fs::is_regular_file(p, ec)) {
            if (!options.quiet)
                std::cerr << "warning: not a file: " << in << "\n";
            continue;
        }
        push_file(p, false);
    }

    if (options.recurse_folder) {
        std::vector<fs::path> scan_roots;
        for (const auto& f : *out) {
            fs::path dir = fs::path(f.path).parent_path();
            if (std::find(scan_roots.begin(), scan_roots.end(), dir) == scan_roots.end())
                scan_roots.push_back(dir);
        }
        for (const auto& root : scan_roots) {
            ec.clear();
            for (const auto& de : fs::recursive_directory_iterator(root, ec)) {
                if (ec) break;
                if (!de.is_regular_file(ec)) continue;
                const bool src = IsSourceFile(de.path());
                const bool hdr = IsHeaderFile(de.path());
                if (src && !options.scan_sources) continue;
                if (hdr && !options.scan_headers) continue;
                if (!src && !hdr) continue;
                const std::string sp = de.path().string();
                bool dup = false;
                for (const auto& f : *out)
                    if (f.path == sp) { dup = true; break; }
                if (!dup) push_file(de.path(), true);
            }
        }
    }

    if (out->empty() && error_out)
        *error_out = "no readable input files";
    return out->size();
}

}  // namespace asf
