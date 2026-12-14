/**
 * This file is part of XER, PipelineContainer subsystem.
 * Copyright (C) 2026 XER Runtime Team
 *
 * PipelineContainer — the XER-branded local CI/CD subsystem.
 * Umbrella header: configuration, container engine, runner, history,
 * artifacts, security. See the subsystem README.md.
 *
 * Modules (branded names):
 *   XER Conveyor  — pipeline executor (pipeline_runner)
 *   XER Harbor    — Docker Engine API localhost client (docker_engine)
 *   XER Ledger    — run history (run_history)
 *   XER Depot     — artifacts and local deployment (artifact_store)
 *   XER Vault     — secrets/jail/confirmations (pipeline_security)
 *   XER Pilot     — UI layer (LSUI/Lua, see README)
 */
#pragma once

#include "artifact_store.h"
#include "docker_engine.h"
#include "pipeline_config.h"
#include "pipeline_runner.h"
#include "pipeline_security.h"
#include "pipeline_types.h"
#include "run_history.h"

namespace XER::Content::PipelineContainer {

// Subsystem/format version.
inline constexpr int kPipelineFormatVersion = 1;
inline constexpr const char* kSubsystemVersion = "0.1.0-mvp";

// Self-contained smoke test of the core (yaml, glob, security,
// history). Returns the number of failures, 0 = success.
// Implementation: pipeline_selftest.cc.
int RunPipelineContainerSelftest();

}  // namespace XER::Content::PipelineContainer
