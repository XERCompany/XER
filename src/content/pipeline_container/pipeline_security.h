/**
 * This file is part of XER, PipelineContainer subsystem.
 * Copyright (C) 2026 XER Runtime Team
 *
 * PipelineSecurity ("XER Vault") — the run security policy:
 *  - path jail checks: artifacts/logs/deploy never leave the
 *    allowed roots;
 *  - secret redaction in journals;
 *  - classification of dangerous operations that require user
 *    confirmation (deploy outside the project, writable custom
 *    mounts, networked commands in local mode).
 */
#pragma once

#include <string>
#include <vector>

namespace XER::Content::PipelineContainer {

class PipelineSecurity {
public:
    // Register a secret value; every later Redact() replaces its
    // occurrences with "***". Empty strings are ignored.
    void AddSecret(const std::string& value);

    // Masks every registered secret in journal text.
    std::string Redact(const std::string& text) const;

    // true when path sits inside root (after canonicalization).
    // Guards against escaping through "..". Symlinks are not resolved.
    static bool PathWithin(const std::string& root,
                           const std::string& path);

    // Heuristic for a dangerous shell command in local mode: deletion
    // outside the project, formatting, writes into system folders,
    // download-and-execute chains. Used to ask for confirmation,
    // not to silently block.
    static bool LooksDangerous(const std::string& command);

    // Default allowed roots for a run: project, results folder,
    // explicit deploy target. Returns canonicalized absolute paths.
    static std::vector<std::string> DefaultAllowedRoots(
        const std::string& project_root,
        const std::string& results_root,
        const std::string& deploy_target);

private:
    std::vector<std::string> secrets_;
};

}  // namespace XER::Content::PipelineContainer
