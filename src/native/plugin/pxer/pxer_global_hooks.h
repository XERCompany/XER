// PXER global hooks integration (universal template)
#pragma once
#include "native/plugin/pxer/pxer_host.h"
#include <string>
#include <unordered_map>

namespace pxer_hooks {

// Call this on any core event you want plugins to intercept
void CallAll(const std::string& event, void* data = nullptr);

} // namespace pxer_hooks
