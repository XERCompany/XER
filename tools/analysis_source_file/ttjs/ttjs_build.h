// ttjs_build.h — ttjs compile pipeline driver: given analyzed sources,
// emits a buildable V8 host project (bindings + shell main + build script)
// that links libv8_monolith and runs JavaScript against the bound C++.
#pragma once
#include "../analysis_types.h"
#include <string>
#include <vector>

namespace asf::ttjs {

struct TtjsBuildOptions {
    std::string module_name = "ASFModule";
    std::string ns = "ttjs";
    std::string v8_include;   // path to v8 headers (include/v8.h parent)
    std::string v8_lib;       // path to libv8_monolith.a
    std::string js_entry;     // optional JS file copied as entry.js
};

// Writes into out_dir: ttjs_bindings.cc, ttjs_shell.cc, build.sh.
// source_files are the original C++ inputs — they compile into the host
// binary next to the generated bindings. Returns true on success.
bool EmitV8HostProject(const std::vector<ResultAnalysisDataSource>& results,
                       const std::vector<std::string>& source_files,
                       const std::string& out_dir,
                       const TtjsBuildOptions& options,
                       std::string* error_out);

}  // namespace asf::ttjs
