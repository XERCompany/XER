/**
 * This file is part of XER, PipelineContainer subsystem.
 * Copyright (C) 2026 XER Runtime Team
 *
 * Self-contained smoke test of the PipelineContainer core: YAML
 * parser, glob, jail/secrets, history. Needs no docker daemon and
 * no network - invoked from host tests or the LSUI console.
 */
#include "pipeline_container.h"
#include "flux/core/flux_log.h"

#include <cstdio>
#include <filesystem>
#include <fstream>

namespace XER::Content::PipelineContainer {

namespace {

int g_failures = 0;

void Check(bool cond, const char* what) {
    if (!cond) {
        ++g_failures;
        XER::Flux::Core::LogError("pipeline", "selftest FAIL: %s", what);
    }
}

const char* kSampleYaml = R"YAML(
# sample pipeline
name: demo-ci
version: 1
run_timeout: 900
project:
  root: .
  readonly: true
engine:
  prefer: auto
  fallback_local: true
variables:
  CONFIGURATION: Release
stages:
  - name: build
    image: example/builder:latest
    workdir: /src
    mounts:
      - type: project
        target: /src
        readonly: true
      - type: artifacts
        target: /out
        readonly: false
    steps:
      - name: compile
        run: cmake --build out --config Release
        timeout: 600
      - name: pack
        run: echo packing
        continue_on_error: true
  - name: test
    local: true
    steps:
      - name: unit
        run: echo testing
  - name: deploy
    confirm: true
    steps:
      - name: copy
        run: echo deploying
artifacts:
  - name: binaries
    path: out/bin/**
    archive: true
deploy:
  target_dir: ./local-deploy
)YAML";

}  // namespace

// Returns the number of failures (0 = success).
int RunPipelineContainerSelftest() {
    g_failures = 0;

    // 1. Pipeline YAML loading
    PipelineLoadResult loaded =
        LoadPipelineText(kSampleYaml, "/tmp/xer-pipe-test");
    Check(loaded.ok, "sample yaml parses");
    if (loaded.ok) {
        const PipelineSpec& spec = loaded.spec;
        Check(spec.name == "demo-ci", "pipeline name");
        Check(spec.stages.size() == 3, "three stages");
        Check(spec.stages[0].name == "build", "stage0 build");
        Check(spec.stages[0].steps.size() == 2, "build has 2 steps");
        Check(spec.stages[0].steps[0].timeout_sec == 600, "step timeout");
        Check(spec.stages[0].mounts.size() == 2, "two mounts");
        Check(spec.stages[0].mounts[1].readonly == false,
              "artifacts writable");
        Check(spec.stages[1].local == true, "test stage local");
        Check(spec.stages[2].confirm == true, "deploy confirm");
        Check(spec.variables.count("CONFIGURATION") == 1, "variables");
        Check(spec.artifacts.size() == 1, "artifact rule");
        Check(spec.artifacts[0].archive == true, "artifact archive flag");
        Check(spec.deploy_target_dir == "./local-deploy", "deploy target");
        Check(spec.run_timeout_sec == 900, "run timeout");
    }

    // 2. Broken YAML is diagnosed with a line number
    PipelineLoadResult bad = LoadPipelineText("stages:\n  - bad indent x",
                                              "/tmp");
    Check(!bad.ok, "broken yaml rejected");

    // 3. Glob
    Check(ArtifactStore::GlobMatch("out/bin/**", "out/bin/x/y.exe"),
          "glob ** deep");
    Check(ArtifactStore::GlobMatch("*.exe", "a.exe"), "glob simple");
    Check(!ArtifactStore::GlobMatch("out/*", "out/a/b"), "glob * no depth");
    Check(ArtifactStore::GlobMatch("out/*", "out/a"), "glob * flat");

    // 4. Security
    PipelineSecurity sec;
    sec.AddSecret("supersecret-token");
    Check(sec.Redact("token=supersecret-token ok") == "token=*** ok",
          "secret redaction");
    Check(PipelineSecurity::LooksDangerous("rm -rf /"), "dangerous rm");
    Check(!PipelineSecurity::LooksDangerous("cmake --build out"),
          "safe command");
    Check(PipelineSecurity::PathWithin("/tmp/root", "/tmp/root/a/b"),
          "jail inside");
    Check(!PipelineSecurity::PathWithin("/tmp/root", "/tmp/root/../evil"),
          "jail escape rejected");

    // 5. History: serialization round-trip
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path tmp =
        fs::temp_directory_path(ec) / "xer-pipe-selftest";
    fs::remove_all(tmp, ec);
    fs::create_directories(tmp, ec);

    RunRecord rec;
    rec.run_id = "test-run-1";
    rec.pipeline_name = "demo-ci";
    rec.project_root = "/tmp/proj";
    rec.status = RunStatus::kSucceeded;
    rec.started_unix = 1000;
    rec.finished_unix = 1010;
    rec.engine_used = "local";
    StepResult step;
    step.stage_name = "build";
    step.step_name = "compile";
    step.status = StepStatus::kSucceeded;
    step.exit_code = 0;
    step.duration_ms = 42;
    rec.steps.push_back(step);

    Check(RunHistory::Append(tmp.generic_string(), rec), "history append");
    const std::vector<RunRecord> loaded_runs =
        RunHistory::Load(tmp.generic_string());
    Check(!loaded_runs.empty(), "history load non-empty");
    if (!loaded_runs.empty()) {
        Check(loaded_runs[0].run_id == "test-run-1", "history run id");
        Check(loaded_runs[0].status == RunStatus::kSucceeded,
              "history status");
        Check(loaded_runs[0].steps.size() == 1, "history steps");
    }

    const std::string json = RunHistory::Serialize(rec);
    Check(json.find("\"status\":\"succeeded\"") != std::string::npos,
          "serialize status");

    fs::remove_all(tmp, ec);

    if (g_failures == 0) {
        XER::Flux::Core::LogInfo("pipeline", "selftest all checks passed");
    }
    return g_failures;
}

}  // namespace XER::Content::PipelineContainer
