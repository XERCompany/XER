#include "err_log_filter.h"

#include <mutex>

namespace XER::ErrorHandler {
namespace {
std::mutex filter_mutex;
}

LogFilter& LogFilter::Instance() {
  static LogFilter inst;
  return inst;
}

void LogFilter::SetMinLevel(std::string_view level) {
  std::lock_guard lock(filter_mutex);
  min_level_rank_ = LevelToRank(level);
}

void LogFilter::AllowComponent(std::string_view component) {
  std::lock_guard lock(filter_mutex);
  allow_components_.emplace(component);
}

void LogFilter::DenyComponent(std::string_view component) {
  std::lock_guard lock(filter_mutex);
  deny_components_.emplace(component);
}

bool LogFilter::ShouldPass(const DiagnosticData& data) const {
  std::lock_guard lock(filter_mutex);
  if (LevelToRank(data.level) < min_level_rank_) return false;
  if (deny_components_.count(data.component)) return false;
  if (!allow_components_.empty() && !allow_components_.count(data.component))
    return false;
  return true;
}

void LogFilter::Reset() {
  std::lock_guard lock(filter_mutex);
  min_level_rank_ = 0;
  allow_components_.clear();
  deny_components_.clear();
}

int LogFilter::LevelToRank(std::string_view level) {
  if (level == "debug") return 0;
  if (level == "info")  return 1;
  if (level == "warn")  return 2;
  if (level == "error") return 3;
  if (level == "fatal") return 4;
  return 0;
}

}  // namespace XER::ErrorHandler
