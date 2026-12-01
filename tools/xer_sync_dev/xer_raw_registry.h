#pragma once
// XerRawRegistry — client for the XERCompany/XERSyncDevRaw configuration
// registry. Fetches per-library XERRaw.txt files directly from raw github
// (no git clone of the registry) and parses target/mode/url/deps/defines.
#include <string>
#include <vector>

namespace xer_sync_dev {

struct XerRaw {
    bool ok = false;
    std::string target, mode, url, build_driver;
    std::vector<std::string> deps;
    std::vector<std::string> defines;  // cmake -D flags or gn args
};

class XerRawRegistry {
public:
    // Fetch + parse libraries/<name>/XERRaw.txt (cached in /tmp).
    static bool Fetch(const std::string& name, XerRaw* out);
};

// Legacy free-function shim.
bool FetchXerRaw(const std::string& name, XerRaw* out);

}  // namespace xer_sync_dev
