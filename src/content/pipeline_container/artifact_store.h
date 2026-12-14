/**
 * This file is part of XER, PipelineContainer subsystem.
 * Copyright (C) 2026 XER Runtime Team
 *
 * ArtifactStore ("XER Depot") - artifact collection after a run:
 * copies files by glob rules (* and **) from the artifacts volume
 * and/or the project into the run folder, optionally zips them via
 * Content::Archive. Project sources are never modified -
 * copying is one-way.
 */
#pragma once

#include "pipeline_types.h"

namespace XER::Content::PipelineContainer {

struct ArtifactCollectResult {
    int files_copied = 0;
    std::vector<std::string> archives;   // paths of created zips
    std::vector<std::string> errors;
};

class ArtifactStore {
public:
    // Collects artifacts per pipeline rules into artifacts_dir.
    // search_root - where rule paths are searched (the artifacts
    // volume, or the project itself in local mode).
    static ArtifactCollectResult Collect(
        const std::vector<ArtifactRule>& rules,
        const std::string& search_root,
        const std::string& artifacts_dir);

    // Local deployment: copies collected artifacts into
    // target_dir (created). Returns false on jail violation
    // or copy failure.
    static bool DeployLocal(const std::string& artifacts_dir,
                            const std::string& target_dir,
                            std::string* error);

    // Simple glob: '*' within a component, '**' any depth.
    static bool GlobMatch(const std::string& pattern,
                          const std::string& path);
};

}  // namespace XER::Content::PipelineContainer
