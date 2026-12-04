#pragma once
// XerRawRegistry — client for the XERCompany/XERSyncDevRaw configuration
// registry. Fetches per-library XERRaw.txt files directly from raw github
// (no git clone of the registry) and parses target/mode/url/deps/defines.
#include <string>
#include <set>
#include <vector>

namespace xer_sync_dev {

struct XerRaw {
    bool ok = false;
    std::string target, mode, url, build_driver, chromium_path;
    std::vector<std::string> deps;
    std::vector<std::string> defines;  // cmake -D flags or gn args
};

class XerRawRegistry {
public:
    // Fetch + parse libraries/<name>/XERRaw.txt (cached in /tmp).
    static bool Fetch(const std::string& name, XerRaw* out);
};

// Target — a registry library with recursive dependency resolution.
//   Target::findDeps(target):
//       for (auto dep : target.deps)
//           if (dep.countDeps != 0) dep.findDeps(dep)
// FindDeps returns the transitive closure in post-order (deepest deps
// first, target last) with each library exactly once — i.e. a valid
// build order.
class Target {
public:
    std::string name;
    XerRaw raw;

    bool Load(const std::string& n);  // fetch own XERRaw from registry

    // Recursive closure. `out` receives post-ordered unique names,
    // `visiting` guards cycles.
    static void FindDeps(const std::string& name,
                         std::vector<std::string>* out,
                         std::set<std::string>* visiting);

    // Convenience: full closure for several seeds, deps-first order.
    static std::vector<std::string> Closure(const std::vector<std::string>& seeds);
};

// Legacy free-function shim.
bool FetchXerRaw(const std::string& name, XerRaw* out);

}  // namespace xer_sync_dev
