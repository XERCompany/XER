/**
 * This file is part of XER, PipelineContainer subsystem.
 * Copyright (C) 2026 XER Runtime Team
 *
 * PipelineRunner ("XER Conveyor") — the pipeline executor: stages in
 * order, steps in containers or the local shell, timeouts, cancel,
 * secret-redacted logs, artifact collection, history recording.
 * Synchronous API — the UI/LSUI layer wraps it in an async_io thread.
 */
#pragma once

#include "pipeline_types.h"

namespace XER::Content::PipelineContainer {

struct RunnerOptions {
    // Results root: defaults to <project>/.xerpipe/runs.
    std::string results_root;
    // Docker Engine API base url; empty = DOCKER_HOST env or
    // http://localhost:2375.
    std::string docker_host;
    // Cache root across runs: defaults to <project>/.xerpipe/cache.
    std::string cache_root;
    // Network inside containers: off by default (NetworkMode none).
    bool network_enabled = false;
    // Secrets to mask in journals.
    std::vector<std::string> secrets;
    // UI callbacks.
    RunEventCallback on_event;
    ConfirmCallback on_confirm;
    // Run without confirmations (console CI mode).
    bool assume_yes = false;
};

class PipelineRunner {
public:
    PipelineRunner();
    ~PipelineRunner();

    PipelineRunner(const PipelineRunner&) = delete;
    PipelineRunner& operator=(const PipelineRunner&) = delete;

    // Executes the whole pipeline and returns the run record.
    // Throws nothing — every failure is reflected in the RunRecord.
    RunRecord Run(const PipelineSpec& spec, const RunnerOptions& options);

    // Cancellation request from another thread: the current step is
    // killed and the run ends with kCancelled.
    void Cancel();

private:
    struct Impl;
    Impl* impl_;
};

}  // namespace XER::Content::PipelineContainer
