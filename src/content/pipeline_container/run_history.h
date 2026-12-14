/**
 * This file is part of XER, PipelineContainer subsystem.
 * Copyright (C) 2026 XER Runtime Team
 *
 * RunHistory ("XER Ledger") — run history: a JSONL journal at
 * <results_root>/history.jsonl plus per-run folders with step logs.
 * Writing needs no external libraries; reading uses jsoncpp when
 * available and degrades to an empty list otherwise.
 */
#pragma once

#include "pipeline_types.h"

namespace XER::Content::PipelineContainer {

class RunHistory {
public:
    // Appends a run record to history.jsonl (creates the directory).
    static bool Append(const std::string& results_root,
                       const RunRecord& record);

    // Reads the newest limit records (newest first).
    static std::vector<RunRecord> Load(const std::string& results_root,
                                       size_t limit = 50);

    // Removes runs older than keep_last including their log and
    // artifact folders. Returns the number removed.
    static size_t Prune(const std::string& results_root, size_t keep_last);

    // Serializes a record into one JSON line (internal, for tests).
    static std::string Serialize(const RunRecord& record);
};

}  // namespace XER::Content::PipelineContainer
