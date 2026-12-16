#include "flux/core/flux_log.h"

#include <cstdio>
#include <string>

#include "absl/strings/string_view.h"

namespace XER::Flux::Core {
namespace {

Logger* g_logger = nullptr;

Logger& DefaultLogger() {
	static Logger logger(FluxConfigFromEnvironment());
	return logger;
}

}  // namespace

void SetGlobalLogger(Logger* logger) {
	g_logger = logger;
}

Logger& GlobalLogger() {
	return g_logger != nullptr ? *g_logger : DefaultLogger();
}

void LogMessage(LogLevel level, std::string_view component,
                std::string_view message) {
	GlobalLogger().Log(level, component, message);
}

void VLogFormat(LogLevel level, std::string_view component, const char* format,
                va_list args) {
	if (!GlobalLogger().ShouldLog(level)) {
		return;
	}
	va_list args_copy;
	va_copy(args_copy, args);
	const int needed = std::vsnprintf(nullptr, 0, format, args_copy);
	va_end(args_copy);
	if (needed < 0) {
		return;
	}
	std::string message(static_cast<size_t>(needed) + 1, '\0');
	std::vsnprintf(message.data(), message.size(), format, args);
	while (!message.empty() &&
	       (message.back() == '\0' || message.back() == '\n' ||
	        message.back() == '\r')) {
		message.pop_back();
	}
	LogMessage(level, component, message);
}

void LogFormat(LogLevel level, std::string_view component, const char* format,
               ...) {
	va_list args;
	va_start(args, format);
	VLogFormat(level, component, format, args);
	va_end(args);
}

void LogDebug(std::string_view component, const char* format, ...) {
	va_list args;
	va_start(args, format);
	VLogFormat(LogLevel::kDebug, component, format, args);
	va_end(args);
}

void LogInfo(std::string_view component, const char* format, ...) {
	va_list args;
	va_start(args, format);
	VLogFormat(LogLevel::kInfo, component, format, args);
	va_end(args);
}

void LogWarning(std::string_view component, const char* format, ...) {
	va_list args;
	va_start(args, format);
	VLogFormat(LogLevel::kWarning, component, format, args);
	va_end(args);
}

void LogError(std::string_view component, const char* format, ...) {
	va_list args;
	va_start(args, format);
	VLogFormat(LogLevel::kError, component, format, args);
	va_end(args);
}

}  // namespace XER::Flux::Core
