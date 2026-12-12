/**
 * This file is part of XER, PipelineContainer subsystem.
 * Copyright (C) 2026 XER Runtime Team
 *
 * Loads pipeline.xerpipe.yaml with the real yaml-cpp library
 * (xer_sync_dev manifest dependency): full YAML 1.2 — anchors,
 * flow style, multi-line scalars, merges.
 */
#pragma once

#include "pipeline_types.h"

namespace XER::Content::PipelineContainer {

struct PipelineLoadResult {
    bool ok = false;
    PipelineSpec spec;
    std::string error;       // human-readable error with line info
    std::string source_file; // absolute path of the loaded file
};

// Loads a pipeline from a YAML file. project_root in the spec is
// resolved relative to the file's directory and normalized to an
// absolute path.
PipelineLoadResult LoadPipelineFile(const std::string& path);

// Parses a pipeline from a string (tests and the UI editor).
PipelineLoadResult LoadPipelineText(const std::string& text,
                                    const std::string& base_dir);

// Logical validation after loading: empty names, duplicate stages,
// mounts without target, etc. Empty string = no errors.
std::string ValidatePipeline(const PipelineSpec& spec);

}  // namespace XER::Content::PipelineContainer
