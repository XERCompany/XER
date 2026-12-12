/**
 * This file is part of XER, PipelineContainer subsystem.
 * Copyright (C) 2026 XER Runtime Team
 */
#include "pipeline_security.h"

#include <algorithm>
#include <filesystem>

namespace XER::Content::PipelineContainer {

namespace fs = std::filesystem;

void PipelineSecurity::AddSecret(const std::string& value) {
    if (!value.empty()) secrets_.push_back(value);
}

std::string PipelineSecurity::Redact(const std::string& text) const {
    std::string out = text;
    for (const std::string& secret : secrets_) {
        size_t pos = 0;
        while ((pos = out.find(secret, pos)) != std::string::npos) {
            out.replace(pos, secret.size(), "***");
            pos += 3;
        }
    }
    return out;
}

bool PipelineSecurity::PathWithin(const std::string& root,
                                  const std::string& path) {
    std::error_code ec;
    const fs::path r = fs::weakly_canonical(fs::path(root), ec);
    const fs::path p = fs::weakly_canonical(fs::path(path), ec);
    if (ec) return false;
    auto ri = r.begin();
    auto pi = p.begin();
    for (; ri != r.end(); ++ri, ++pi) {
        if (pi == p.end() || *pi != *ri) return false;
    }
    return true;
}

bool PipelineSecurity::LooksDangerous(const std::string& command) {
    std::string lower = command;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return (char)std::tolower(c); });

    static const char* kPatterns[] = {
        // recursive deletion outside obvious build folders
        "rm -rf /", "rm -rf c:", "rm -rf ~", "rmdir /s /q c:\\",
        "del /s /q c:\\", "format ", "diskpart",
        // executing downloaded content
        "| sh", "| bash", "| powershell", "iex(", "invoke-expression",
        // system registry branches/folders
        "hklm\\", "c:\\windows\\system32",
        // disabling protections
        "set-mppreference", "disable-computerrestore",
    };
    for (const char* pat : kPatterns) {
        if (lower.find(pat) != std::string::npos) return true;
    }
    return false;
}

std::vector<std::string> PipelineSecurity::DefaultAllowedRoots(
    const std::string& project_root,
    const std::string& results_root,
    const std::string& deploy_target) {
    std::vector<std::string> roots;
    std::error_code ec;
    for (const std::string& r : {project_root, results_root, deploy_target}) {
        if (r.empty()) continue;
        fs::path canon = fs::weakly_canonical(fs::path(r), ec);
        if (!ec) roots.push_back(canon.generic_string());
    }
    return roots;
}

}  // namespace XER::Content::PipelineContainer
