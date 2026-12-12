/**
 * This file is part of XER, PipelineContainer subsystem.
 * Copyright (C) 2026 XER Runtime Team
 *
 * PipelineContainer ("XER Conveyor") — local CI/CD subsystem:
 * runs pipelines for a project folder on the user's machine inside
 * isolated Docker containers (or the host shell for local steps),
 * with no Git or cloud requirement. See the subsystem README.md.
 */
#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace XER::Content::PipelineContainer {

// --- Pipeline configuration (the pipeline.xerpipe.yaml shape) -------------

enum class EngineKind {
    kAuto,    // docker via the HTTP API; local only when fallback allows
    kDocker,
    kLocal,   // no containers — steps execute in the host shell
};

enum class MountKind {
    kProject,    // project root; read-only by default
    kArtifacts,  // writable per-run artifacts volume
    kCache,      // reusable cache across runs
    kCustom,     // explicit host path — requires confirm when writable
};

struct MountSpec {
    MountKind kind = MountKind::kProject;
    std::string host_path;   // for kCustom; otherwise resolved by the runner
    std::string target;      // in-container path, e.g. /src
    bool readonly = true;
};

struct StepSpec {
    std::string name;
    std::string run;                    // shell command inside the container
    std::string workdir;                // empty = stage/default workdir
    std::map<std::string, std::string> env;
    int timeout_sec = 0;                // 0 = stage/run timeout applies
    bool continue_on_error = false;
};

struct StageSpec {
    std::string name;                   // build / test / deploy / arbitrary
    std::string image;                  // container image; empty = local
    bool local = false;                 // force execution outside containers
    bool confirm = false;               // dangerous stage — needs confirmation
    std::string workdir;                // working directory in the container
    std::vector<MountSpec> mounts;
    std::vector<StepSpec> steps;
    std::map<std::string, std::string> env;
    int timeout_sec = 0;
};

struct ArtifactRule {
    std::string name;                   // logical artifact set name
    std::string path;                   // glob relative to the search root
    bool archive = false;               // also pack into zip via Content::Archive
};

struct PipelineSpec {
    std::string name;
    int version = 1;
    std::string project_root;           // relative to the pipeline file
    bool project_readonly = true;       // never modify sources
    EngineKind engine = EngineKind::kAuto;
    bool fallback_local = true;         // allow local mode when docker is down
    std::map<std::string, std::string> variables;
    std::vector<StageSpec> stages;
    std::vector<ArtifactRule> artifacts;
    std::string deploy_target_dir;      // local deployment target (deploy)
    int run_timeout_sec = 3600;         // overall run timeout
};

// --- Run state -------------------------------------------------------------

enum class RunStatus {
    kPending,
    kRunning,
    kSucceeded,
    kFailed,
    kCancelled,
    kTimeout,
};

enum class StepStatus {
    kPending,
    kRunning,
    kSucceeded,
    kFailed,
    kSkipped,
    kTimeout,
};

struct StepResult {
    std::string stage_name;
    std::string step_name;
    StepStatus status = StepStatus::kPending;
    int exit_code = -1;
    int64_t duration_ms = 0;
    std::string log_file;    // captured stdout/stderr path
    std::string error;       // short failure reason
};

struct RunRecord {
    std::string run_id;          // yyyyMMdd-HHmmss-xxxx style unique id
    std::string pipeline_name;
    std::string project_root;    // absolute path
    RunStatus status = RunStatus::kPending;
    int64_t started_unix = 0;
    int64_t finished_unix = 0;
    std::vector<StepResult> steps;
    std::string engine_used;     // docker api <url> / local
    std::string artifacts_dir;   // where run artifacts were collected
    std::string error;
};

// Progress event for the UI/journal layer.
struct RunEvent {
    enum class Kind {
        kRunStarted,
        kStageStarted,
        kStepStarted,
        kStepOutput,      // incremental output (already secret-redacted)
        kStepFinished,
        kStageFinished,
        kRunFinished,
        kEngineWarning,
    };
    Kind kind = Kind::kRunStarted;
    std::string stage;
    std::string step;
    std::string text;
    int64_t unix_time = 0;
};

using RunEventCallback = std::function<void(const RunEvent&)>;

// Confirmation callback for dangerous operations in the UI layer.
using ConfirmCallback = std::function<bool(const std::string& stage_name,
                                           const std::string& reason)>;

}  // namespace XER::Content::PipelineContainer
