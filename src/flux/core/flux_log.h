#pragma once

#include <cstdarg>
#include <string_view>

#include "flux/core/flux_config.h"
#include "flux/core/logger.h"

namespace XER::Flux::Core {

// Process-wide logger hook for modules that do not hold a Logger*.
// app_main installs the FluxCore logger after Initialize(); standalone
// tools without FluxCore fall back to a default logger configured from
// the environment (XER_LOG_LEVEL etc.) so output still reaches the
// console through the flux terminal renderer.
void SetGlobalLogger(Logger* logger);
Logger& GlobalLogger();

void LogMessage(LogLevel level, std::string_view component,
                std::string_view message);
void VLogFormat(LogLevel level, std::string_view component, const char* format,
                va_list args);
void LogFormat(LogLevel level, std::string_view component, const char* format,
               ...);
void LogDebug(std::string_view component, const char* format, ...);
void LogInfo(std::string_view component, const char* format, ...);
void LogWarning(std::string_view component, const char* format, ...);
void LogError(std::string_view component, const char* format, ...);

}  // namespace XER::Flux::Core
