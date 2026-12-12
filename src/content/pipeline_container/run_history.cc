/**
 * This file is part of XER, PipelineContainer subsystem.
 * Copyright (C) 2026 XER Runtime Team
 */
#include "run_history.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

#if __has_include(<jsoncpp/json/json.h>)
#  include <jsoncpp/json/json.h>
#  define XER_PIPE_HAS_JSONCPP 1
#elif __has_include(<json/json.h>)
#  include <json/json.h>
#  define XER_PIPE_HAS_JSONCPP 1
#endif

namespace XER::Content::PipelineContainer {

namespace fs = std::filesystem;

namespace {

std::string JsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if ((unsigned char)c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out += c;
                }
        }
    }
    return out;
}

const char* StatusName(RunStatus s) {
    switch (s) {
        case RunStatus::kPending: return "pending";
        case RunStatus::kRunning: return "running";
        case RunStatus::kSucceeded: return "succeeded";
        case RunStatus::kFailed: return "failed";
        case RunStatus::kCancelled: return "cancelled";
        case RunStatus::kTimeout: return "timeout";
    }
    return "pending";
}

const char* StepStatusName(StepStatus s) {
    switch (s) {
        case StepStatus::kPending: return "pending";
        case StepStatus::kRunning: return "running";
        case StepStatus::kSucceeded: return "succeeded";
        case StepStatus::kFailed: return "failed";
        case StepStatus::kSkipped: return "skipped";
        case StepStatus::kTimeout: return "timeout";
    }
    return "pending";
}

RunStatus ParseRunStatus(const std::string& s) {
    if (s == "running") return RunStatus::kRunning;
    if (s == "succeeded") return RunStatus::kSucceeded;
    if (s == "failed") return RunStatus::kFailed;
    if (s == "cancelled") return RunStatus::kCancelled;
    if (s == "timeout") return RunStatus::kTimeout;
    return RunStatus::kPending;
}

StepStatus ParseStepStatus(const std::string& s) {
    if (s == "running") return StepStatus::kRunning;
    if (s == "succeeded") return StepStatus::kSucceeded;
    if (s == "failed") return StepStatus::kFailed;
    if (s == "skipped") return StepStatus::kSkipped;
    if (s == "timeout") return StepStatus::kTimeout;
    return StepStatus::kPending;
}

}  // namespace

std::string RunHistory::Serialize(const RunRecord& record) {
    std::ostringstream os;
    os << "{\"run_id\":\"" << JsonEscape(record.run_id) << "\""
       << ",\"pipeline\":\"" << JsonEscape(record.pipeline_name) << "\""
       << ",\"project\":\"" << JsonEscape(record.project_root) << "\""
       << ",\"status\":\"" << StatusName(record.status) << "\""
       << ",\"started\":" << record.started_unix
       << ",\"finished\":" << record.finished_unix
       << ",\"engine\":\"" << JsonEscape(record.engine_used) << "\""
       << ",\"artifacts_dir\":\"" << JsonEscape(record.artifacts_dir)
       << "\""
       << ",\"error\":\"" << JsonEscape(record.error) << "\""
       << ",\"steps\":[";
    bool first = true;
    for (const StepResult& step : record.steps) {
        if (!first) os << ",";
        first = false;
        os << "{\"stage\":\"" << JsonEscape(step.stage_name) << "\""
           << ",\"step\":\"" << JsonEscape(step.step_name) << "\""
           << ",\"status\":\"" << StepStatusName(step.status) << "\""
           << ",\"exit_code\":" << step.exit_code
           << ",\"duration_ms\":" << step.duration_ms
           << ",\"log\":\"" << JsonEscape(step.log_file) << "\""
           << ",\"error\":\"" << JsonEscape(step.error) << "\"}";
    }
    os << "]}";
    return os.str();
}

bool RunHistory::Append(const std::string& results_root,
                        const RunRecord& record) {
    std::error_code ec;
    fs::create_directories(fs::path(results_root), ec);
    std::ofstream out(
        fs::path(results_root) / "history.jsonl",
        std::ios::binary | std::ios::app);
    if (!out) return false;
    out << Serialize(record) << "\n";
    return (bool)out;
}

std::vector<RunRecord> RunHistory::Load(const std::string& results_root,
                                        size_t limit) {
    std::vector<RunRecord> records;
#ifdef XER_PIPE_HAS_JSONCPP
    std::ifstream in(fs::path(results_root) / "history.jsonl",
                     std::ios::binary);
    if (!in) return records;

    std::string line;
    while (std::getline(in, line)) {
        if (line.empty()) continue;
        Json::Value root;
        Json::CharReaderBuilder rb;
        std::string errs;
        std::istringstream is(line);
        if (!Json::parseFromStream(rb, is, &root, &errs)) continue;

        RunRecord rec;
        rec.run_id = root.get("run_id", "").asString();
        rec.pipeline_name = root.get("pipeline", "").asString();
        rec.project_root = root.get("project", "").asString();
        rec.status = ParseRunStatus(root.get("status", "").asString());
        rec.started_unix = root.get("started", 0).asInt64();
        rec.finished_unix = root.get("finished", 0).asInt64();
        rec.engine_used = root.get("engine", "").asString();
        rec.artifacts_dir = root.get("artifacts_dir", "").asString();
        rec.error = root.get("error", "").asString();
        for (const auto& js : root["steps"]) {
            StepResult step;
            step.stage_name = js.get("stage", "").asString();
            step.step_name = js.get("step", "").asString();
            step.status = ParseStepStatus(js.get("status", "").asString());
            step.exit_code = js.get("exit_code", -1).asInt();
            step.duration_ms = js.get("duration_ms", 0).asInt64();
            step.log_file = js.get("log", "").asString();
            step.error = js.get("error", "").asString();
            rec.steps.push_back(std::move(step));
        }
        records.push_back(std::move(rec));
    }
#else
    (void)results_root;
#endif
    std::reverse(records.begin(), records.end());
    if (records.size() > limit) records.resize(limit);
    return records;
}

size_t RunHistory::Prune(const std::string& results_root,
                         size_t keep_last) {
    std::error_code ec;
    std::vector<fs::path> dirs;
    const fs::path root(results_root);
    if (!fs::is_directory(root, ec)) return 0;
    for (const auto& entry : fs::directory_iterator(root, ec)) {
        if (entry.is_directory(ec)) dirs.push_back(entry.path());
    }
    std::sort(dirs.begin(), dirs.end());
    if (dirs.size() <= keep_last) return 0;
    size_t removed = 0;
    for (size_t i = 0; i + keep_last < dirs.size(); ++i) {
        fs::remove_all(dirs[i], ec);
        ++removed;
    }
    return removed;
}

}  // namespace XER::Content::PipelineContainer
