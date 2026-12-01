#pragma once
// DepBuilder — builds every synced dep through its generated
// xer-<name>.cmake patch into third_party/.xersync-build, in topological
// include-graph order, with per-dep isolation, install-prefix chaining
// and registry-driven configure overrides.
#include "common.h"
#include "manifest.h"
#include "commands.h"

namespace xer_sync_dev {

class DepBuilder {
public:
    static int BuildAll(const Manifest& m, const Options& o);
};

}  // namespace xer_sync_dev
