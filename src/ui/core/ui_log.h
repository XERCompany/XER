#pragma once

// The full runtime routes UI diagnostics through Flux. Standalone widget
// tools use the same call sites without provisioning the terminal backend.
#ifdef XER_UI_STANDALONE
#include <cstdio>
#include <string_view>

namespace XER::UI::Diagnostics {
template<class... Args>
void Write(std::string_view component, const char* format, Args... args) {
    std::fprintf(stderr, "[%.*s] ", static_cast<int>(component.size()), component.data());
    std::fprintf(stderr, format, args...);
    std::fputc('\n', stderr);
}

template<class... Args> void LogError(Args... args) { Write(args...); }
template<class... Args> void LogWarning(Args... args) { Write(args...); }
template<class... Args> void LogInfo(Args... args) { Write(args...); }
template<class... Args> void LogDebug(Args... args) { Write(args...); }
}  // namespace XER::UI::Diagnostics
#else
#include "flux/core/flux_log.h"
namespace XER::UI { namespace Diagnostics = XER::Flux::Core; }
#endif
