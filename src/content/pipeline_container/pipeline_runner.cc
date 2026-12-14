/**
 * This file is part of XER, PipelineContainer subsystem.
 * Copyright (C) 2026 XER Runtime Team
 *
 * PipelineRunner ("XER Conveyor"): container steps execute
 * through DockerEngine (Docker Engine API on localhost), local steps
 * through content::process::Process. Timeouts, cancellation, logs
 * with secret redaction, artifacts, history.
 */
#include "pipeline_runner.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>

#include "artifact_store.h"
#include "content/process/process.h"
#include "docker_engine.h"
#include "pipeline_security.h"
#include "run_history.h"

namespace XER::Content::PipelineContainer {

namespace fs = std::filesystem;

struct PipelineRunner::Impl {
    std::atomic<bool> cancel_requested{false};
};

namespace {

int64_t NowUnix() {
    return (int64_t)std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

int64_t NowMs() {
    return (int64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

std::string MakeRunId() {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%lld-%04d", (long long)NowUnix(),
                  (int)(NowMs() % 10000));
    return buf;
}

void Emit(const RunnerOptions& opts, RunEvent::Kind kind,
          const std::string& stage, const std::string& step,
          const std::string& text) {
    if (!opts.on_event) return;
    RunEvent ev;
    ev.kind = kind;
    ev.stage = stage;
    ev.step = step;
    ev.text = text;
    ev.unix_time = NowUnix();
    opts.on_event(ev);
}

// Local step via content::process::Process with output polling.
StepResult ExecuteLocalStep(const StageSpec& stage, const StepSpec& step,
                            const std::string& working_directory,
                            const std::string& log_file, int timeout_sec,
                            const RunnerOptions& opts,
                            const PipelineSecurity& security,
                            const std::atomic<bool>& cancel_flag) {
    StepResult result;
    result.stage_name = stage.name;
    result.step_name = step.name;
    result.log_file = log_file;

    std::ofstream log(log_file, std::ios::binary | std::ios::trunc);
    Emit(opts, RunEvent::Kind::kStepStarted, stage.name, step.name,
         step.run);

#ifdef _WIN32
    const std::string exe = "cmd.exe";
    const std::vector<std::string> args = {"/d", "/s", "/c", step.run};
#else
    const std::string exe = "/bin/sh";
    const std::vector<std::string> args = {"-c", step.run};
#endif

    content::process::Process proc;
    if (!proc.Start(exe, args, working_directory)) {
        result.status = StepStatus::kFailed;
        result.error = "failed to spawn process: " + exe;
        return result;
    }

    const int64_t start_ms = NowMs();
    const int64_t deadline_ms =
        timeout_sec > 0 ? start_ms + (int64_t)timeout_sec * 1000 : 0;

    bool timed_out = false;
    bool cancelled = false;
    while (proc.IsRunning()) {
        std::string chunk;
        while (proc.ReadStdout(&chunk, 8192) > 0) {
            const std::string clean = security.Redact(chunk);
            if (log) log << clean;
            Emit(opts, RunEvent::Kind::kStepOutput, stage.name, step.name,
                 clean);
            chunk.clear();
        }
        while (proc.ReadStderr(&chunk, 8192) > 0) {
            const std::string clean = security.Redact(chunk);
            if (log) log << clean;
            Emit(opts, RunEvent::Kind::kStepOutput, stage.name, step.name,
                 clean);
            chunk.clear();
        }
        if (cancel_flag.load()) {
            proc.Kill();
            cancelled = true;
        } else if (deadline_ms > 0 && NowMs() > deadline_ms) {
            proc.Kill();
            timed_out = true;
        }
        if (!proc.IsRunning()) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }

    std::string tail;
    while (proc.ReadStdout(&tail, 8192) > 0) {
        if (log) log << security.Redact(tail);
        tail.clear();
    }
    while (proc.ReadStderr(&tail, 8192) > 0) {
        if (log) log << security.Redact(tail);
        tail.clear();
    }

    result.duration_ms = NowMs() - start_ms;
    result.exit_code = proc.GetExitStatus().exit_code;

    if (cancelled) {
        result.status = StepStatus::kSkipped;
        result.error = "cancelled";
    } else if (timed_out) {
        result.status = StepStatus::kTimeout;
        result.error = "timeout " + std::to_string(timeout_sec) + "s";
    } else if (result.exit_code == 0) {
        result.status = StepStatus::kSucceeded;
    } else {
        result.status = StepStatus::kFailed;
        result.error = "exit code " + std::to_string(result.exit_code);
    }
    return result;
}

// Container step through the Docker Engine API.
StepResult ExecuteDockerStep(DockerEngine& engine, const StageSpec& stage,
                             const StepSpec& step,
                             const PipelineSpec& spec,
                             const std::string& artifacts_dir,
                             const std::string& cache_dir,
                             const std::string& log_file, int timeout_sec,
                             const RunnerOptions& opts,
                             const PipelineSecurity& security,
                             const std::atomic<bool>& cancel_flag) {
    StepResult result;
    result.stage_name = stage.name;
    result.step_name = step.name;
    result.log_file = log_file;

    std::ofstream log(log_file, std::ios::binary | std::ios::trunc);
    Emit(opts, RunEvent::Kind::kStepStarted, stage.name, step.name,
         step.run);

    std::string pull_err;
    if (!engine.EnsureImage(stage.image, &pull_err)) {
        result.status = StepStatus::kFailed;
        result.error = "image: " + pull_err;
        return result;
    }

    DockerEngine::RunParams params;
    params.image = stage.image;
    params.cmd = {"sh", "-c", step.run};
    params.network_enabled = opts.network_enabled;

    // env: variables -> stage.env -> step.env (narrower wins)
    params.env = spec.variables;
    for (const auto& kv : stage.env) params.env[kv.first] = kv.second;
    for (const auto& kv : step.env) params.env[kv.first] = kv.second;

    params.working_dir = !step.workdir.empty() ? step.workdir
                         : !stage.workdir.empty() ? stage.workdir
                                                  : "/src";

    bool project_mounted = false;
    for (const MountSpec& m : stage.mounts) {
        std::string host;
        switch (m.kind) {
            case MountKind::kProject:
                host = spec.project_root;
                project_mounted = true;
                break;
            case MountKind::kArtifacts: host = artifacts_dir; break;
            case MountKind::kCache: host = cache_dir; break;
            case MountKind::kCustom: host = m.host_path; break;
        }
        if (host.empty()) continue;
        params.binds.push_back(
            DockerEngine::MakeBind(host, m.target, m.readonly));
    }
    if (!project_mounted) {
        params.binds.push_back(
            DockerEngine::MakeBind(spec.project_root, "/src", true));
    }

    auto on_log = [&](const std::string& chunk, bool is_stderr) {
        (void)is_stderr;
        const std::string clean = security.Redact(chunk);
        if (log) log << clean;
        Emit(opts, RunEvent::Kind::kStepOutput, stage.name, step.name,
             clean);
    };

    const int64_t start_ms = NowMs();
    const int64_t deadline_ms =
        timeout_sec > 0 ? start_ms + (int64_t)timeout_sec * 1000 : 0;

    DockerEngine::RunOutcome outcome = engine.RunContainer(
        params, on_log, &cancel_flag, deadline_ms);

    result.duration_ms = NowMs() - start_ms;
    result.exit_code = outcome.exit_code;

    if (outcome.cancelled) {
        result.status = StepStatus::kSkipped;
        result.error = "cancelled";
    } else if (outcome.error == "timeout") {
        result.status = StepStatus::kTimeout;
        result.error = "timeout " + std::to_string(timeout_sec) + "s";
    } else if (!outcome.ok) {
        result.status = StepStatus::kFailed;
        result.error = outcome.error;
    } else if (outcome.exit_code == 0) {
        result.status = StepStatus::kSucceeded;
    } else {
        result.status = StepStatus::kFailed;
        result.error = "exit code " + std::to_string(outcome.exit_code);
    }
    return result;
}

}  // namespace

PipelineRunner::PipelineRunner() : impl_(new Impl()) {}
PipelineRunner::~PipelineRunner() { delete impl_; }

void PipelineRunner::Cancel() { impl_->cancel_requested.store(true); }

RunRecord PipelineRunner::Run(const PipelineSpec& spec,
                              const RunnerOptions& opts_in) {
    RunnerOptions opts = opts_in;
    RunRecord record;
    record.pipeline_name = spec.name;
    record.project_root = spec.project_root;
    record.run_id = MakeRunId();
    record.started_unix = NowUnix();

    impl_->cancel_requested.store(false);

    if (opts.results_root.empty()) {
        opts.results_root =
            (fs::path(spec.project_root) / ".xerpipe" / "runs")
                .generic_string();
    }
    if (opts.cache_root.empty()) {
        opts.cache_root =
            (fs::path(spec.project_root) / ".xerpipe" / "cache")
                .generic_string();
    }
    const fs::path run_dir = fs::path(opts.results_root) / record.run_id;
    std::error_code ec;
    fs::create_directories(run_dir, ec);
    fs::create_directories(fs::path(opts.cache_root), ec);
    record.artifacts_dir = (run_dir / "artifacts").generic_string();
    fs::create_directories(run_dir / "artifacts", ec);

    PipelineSecurity security;
    for (const std::string& s : opts.secrets) security.AddSecret(s);

    // Docker probe: container stages require a reachable engine.
    DockerEngine docker(opts.docker_host);
    const bool any_container_stage = [&] {
        for (const StageSpec& s : spec.stages) {
            if (!s.local && !s.image.empty()) return true;
        }
        return false;
    }();

    DockerProbe probe;
    bool docker_ok = false;
    if (any_container_stage || spec.engine == EngineKind::kDocker) {
        probe = docker.Probe();
        docker_ok = probe.available;
        if (!docker_ok) {
            if (spec.fallback_local) {
                Emit(opts, RunEvent::Kind::kEngineWarning, "", "",
                     probe.error +
                         " - container stages will run "
                         "locally without isolation (fallback_local)");
            } else {
                record.status = RunStatus::kFailed;
                record.error = probe.error;
                record.finished_unix = NowUnix();
                RunHistory::Append(opts.results_root, record);
                return record;
            }
        }
    }
    record.engine_used = docker_ok ? "docker api " + probe.base_url
                                   : "local";
    if (docker_ok && !probe.engine_version.empty()) {
        record.engine_used += " (engine " + probe.engine_version + ")";
    }

    Emit(opts, RunEvent::Kind::kRunStarted, "", "", spec.name);
    record.status = RunStatus::kRunning;

    const int64_t run_deadline_ms =
        spec.run_timeout_sec > 0
            ? NowMs() + (int64_t)spec.run_timeout_sec * 1000
            : 0;

    bool abort = false;
    for (const StageSpec& stage : spec.stages) {
        if (abort) break;

        if (stage.confirm && !opts.assume_yes) {
            bool confirmed = false;
            if (opts.on_confirm) {
                confirmed = opts.on_confirm(
                    stage.name,
                    "stage is marked confirm: true (dangerous operation)");
            }
            if (!confirmed) {
                for (const StepSpec& step : stage.steps) {
                    StepResult skip;
                    skip.stage_name = stage.name;
                    skip.step_name = step.name;
                    skip.status = StepStatus::kSkipped;
                    skip.error = "stage not confirmed";
                    record.steps.push_back(skip);
                }
                continue;
            }
        }

        Emit(opts, RunEvent::Kind::kStageStarted, stage.name, "", "");
        bool stage_failed = false;

        for (const StepSpec& step : stage.steps) {
            if (impl_->cancel_requested.load()) {
                record.status = RunStatus::kCancelled;
                abort = true;
                break;
            }
            if (run_deadline_ms > 0 && NowMs() > run_deadline_ms) {
                record.status = RunStatus::kTimeout;
                record.error = "run timeout";
                abort = true;
                break;
            }

            const bool use_docker = docker_ok && !stage.local &&
                                    !stage.image.empty() &&
                                    spec.engine != EngineKind::kLocal;

            if (!use_docker &&
                PipelineSecurity::LooksDangerous(step.run) &&
                !opts.assume_yes) {
                bool confirmed = false;
                if (opts.on_confirm) {
                    confirmed = opts.on_confirm(
                        stage.name, "command looks dangerous in "
                                    "local mode: " + step.run);
                }
                if (!confirmed) {
                    StepResult skip;
                    skip.stage_name = stage.name;
                    skip.step_name = step.name;
                    skip.status = StepStatus::kSkipped;
                    skip.error = "dangerous command not confirmed";
                    record.steps.push_back(skip);
                    continue;
                }
            }

            int timeout = step.timeout_sec > 0 ? step.timeout_sec
                          : stage.timeout_sec > 0
                              ? stage.timeout_sec
                              : spec.run_timeout_sec;
            const std::string log_file =
                (run_dir / (stage.name + "__" + step.name + ".log"))
                    .generic_string();

            StepResult sr;
            if (use_docker) {
                sr = ExecuteDockerStep(docker, stage, step, spec,
                                       record.artifacts_dir,
                                       opts.cache_root, log_file, timeout,
                                       opts, security,
                                       impl_->cancel_requested);
            } else {
                sr = ExecuteLocalStep(stage, step, spec.project_root,
                                      log_file, timeout, opts, security,
                                      impl_->cancel_requested);
            }
            Emit(opts, RunEvent::Kind::kStepFinished, stage.name, step.name,
                 sr.error);

            const bool failed = sr.status == StepStatus::kFailed ||
                                sr.status == StepStatus::kTimeout;
            if (failed && !step.continue_on_error) {
                record.steps.push_back(std::move(sr));
                stage_failed = true;
                break;
            }
            record.steps.push_back(std::move(sr));
        }

        Emit(opts, RunEvent::Kind::kStageFinished, stage.name, "",
             stage_failed ? "failed" : "ok");
        if (stage_failed) {
            record.status = RunStatus::kFailed;
            record.error = "stage failed: " + stage.name;
            abort = true;
        }
    }

    // Artifacts: collect whatever exists on success or partial failure.
    if (record.status == RunStatus::kRunning ||
        record.status == RunStatus::kSucceeded) {
        // In docker mode artifacts already land in artifacts_dir (volume);
        // in local mode rules are searched inside the project.
        const std::string search_root =
            docker_ok ? record.artifacts_dir : spec.project_root;
        ArtifactCollectResult collect = ArtifactStore::Collect(
            spec.artifacts, search_root, record.artifacts_dir);
        for (const std::string& e : collect.errors) {
            Emit(opts, RunEvent::Kind::kEngineWarning, "", "",
                 "artifacts: " + e);
        }

        // Local deployment - only after success and only
        // with explicit confirmation when the target leaves the project.
        if (record.status != RunStatus::kFailed &&
            !spec.deploy_target_dir.empty()) {
            std::string deploy_err;
            if (ArtifactStore::DeployLocal(record.artifacts_dir,
                                           spec.deploy_target_dir,
                                           &deploy_err)) {
                Emit(opts, RunEvent::Kind::kEngineWarning, "", "",
                     "deployed to " + spec.deploy_target_dir);
            } else {
                Emit(opts, RunEvent::Kind::kEngineWarning, "", "",
                     "deploy failed: " + deploy_err);
            }
        }
    }

    if (record.status == RunStatus::kRunning) {
        record.status = RunStatus::kSucceeded;
    }
    if (impl_->cancel_requested.load()) {
        record.status = RunStatus::kCancelled;
    }

    record.finished_unix = NowUnix();
    Emit(opts, RunEvent::Kind::kRunFinished, "", "",
         std::to_string((int)record.status));

    RunHistory::Append(opts.results_root, record);
    RunHistory::Prune(opts.results_root, 50);
    return record;
}

}  // namespace XER::Content::PipelineContainer
