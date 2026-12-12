/**
 * This file is part of XER, PipelineContainer subsystem.
 * Copyright (C) 2026 XER Runtime Team
 */
#include "artifact_store.h"

#include <filesystem>

#include "content/archive/archive_manager.h"

namespace XER::Content::PipelineContainer {

namespace fs = std::filesystem;

namespace {

bool ComponentMatch(const std::string& pat, const std::string& text) {
    // '*' within a single path component
    size_t p = 0, t = 0, star = std::string::npos, star_t = 0;
    while (t < text.size()) {
        if (p < pat.size() && (pat[p] == '?' || pat[p] == text[t])) {
            ++p;
            ++t;
        } else if (p < pat.size() && pat[p] == '*') {
            star = p++;
            star_t = t;
        } else if (star != std::string::npos) {
            p = star + 1;
            t = ++star_t;
        } else {
            return false;
        }
    }
    while (p < pat.size() && pat[p] == '*') ++p;
    return p == pat.size();
}

std::vector<std::string> Split(const std::string& path) {
    std::vector<std::string> parts;
    std::string cur;
    for (char c : path) {
        if (c == '/' || c == '\\') {
            if (!cur.empty()) {
                parts.push_back(cur);
                cur.clear();
            }
        } else {
            cur += c;
        }
    }
    if (!cur.empty()) parts.push_back(cur);
    return parts;
}

bool MatchParts(const std::vector<std::string>& pp, size_t pi,
                const std::vector<std::string>& tp, size_t ti) {
    while (pi < pp.size()) {
        if (pp[pi] == "**") {
            if (pi + 1 == pp.size()) return true;
            for (size_t skip = ti; skip <= tp.size(); ++skip) {
                if (MatchParts(pp, pi + 1, tp, skip)) return true;
            }
            return false;
        }
        if (ti >= tp.size() || !ComponentMatch(pp[pi], tp[ti])) {
            return false;
        }
        ++pi;
        ++ti;
    }
    return ti == tp.size();
}

void CollectRecursive(const fs::path& dir, const fs::path& root,
                      const std::vector<std::string>& pat_parts,
                      std::vector<fs::path>* hits) {
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        const fs::path rel = fs::relative(entry.path(), root, ec);
        if (ec) continue;
        const std::string rel_str = rel.generic_string();
        if (ArtifactStore::GlobMatch(
                [&] {
                    std::string j;
                    for (size_t i = 0; i < pat_parts.size(); ++i) {
                        if (i) j += '/';
                        j += pat_parts[i];
                    }
                    return j;
                }(),
                rel_str)) {
            if (!entry.is_directory(ec)) hits->push_back(entry.path());
        }
        if (entry.is_directory(ec)) {
            CollectRecursive(entry.path(), root, pat_parts, hits);
        }
    }
}

}  // namespace

bool ArtifactStore::GlobMatch(const std::string& pattern,
                              const std::string& path) {
    return MatchParts(Split(pattern), 0, Split(path), 0);
}

ArtifactCollectResult ArtifactStore::Collect(
    const std::vector<ArtifactRule>& rules,
    const std::string& search_root,
    const std::string& artifacts_dir) {
    ArtifactCollectResult result;
    std::error_code ec;
    fs::create_directories(fs::path(artifacts_dir), ec);

    for (const ArtifactRule& rule : rules) {
        const std::vector<std::string> pat_parts = Split(rule.path);
        std::vector<fs::path> hits;
        const fs::path root(search_root);
        if (!fs::is_directory(root, ec)) {
            result.errors.push_back("search root missing: " + search_root);
            continue;
        }
        CollectRecursive(root, root, pat_parts, &hits);

        const fs::path out_dir = fs::path(artifacts_dir) / rule.name;
        fs::create_directories(out_dir, ec);

        std::vector<XER::Content::Archive::AddItem> items;
        for (const fs::path& hit : hits) {
            const fs::path rel = fs::relative(hit, root, ec);
            const fs::path dst = out_dir / rel;
            fs::create_directories(dst.parent_path(), ec);
            fs::copy_file(hit, dst,
                          fs::copy_options::overwrite_existing, ec);
            if (ec) {
                result.errors.push_back("copy failed: " +
                                        hit.generic_string());
                ec.clear();
                continue;
            }
            ++result.files_copied;
            XER::Content::Archive::AddItem item;
            item.disk_path = dst.generic_string();
            item.arcname = rel.generic_string();
            items.push_back(std::move(item));
        }

        if (rule.archive && !items.empty()) {
            const std::string zip_path =
                (fs::path(artifacts_dir) / (rule.name + ".zip"))
                    .generic_string();
            std::string err;
            if (!XER::Content::Archive::ArchiveManager::Create(zip_path,
                                                               &err)) {
                result.errors.push_back("zip create: " + err);
                continue;
            }
            int64_t added = 0;
            if (!XER::Content::Archive::ArchiveManager::AddFiles(
                    zip_path, items, &added, &err)) {
                result.errors.push_back("zip add: " + err);
            } else {
                result.archives.push_back(zip_path);
            }
        }
    }
    return result;
}

bool ArtifactStore::DeployLocal(const std::string& artifacts_dir,
                                const std::string& target_dir,
                                std::string* error) {
    std::error_code ec;
    const fs::path src(artifacts_dir);
    const fs::path dst(target_dir);
    if (!fs::is_directory(src, ec)) {
        if (error) *error = "artifacts dir missing: " + artifacts_dir;
        return false;
    }
    fs::create_directories(dst, ec);
    fs::copy(src, dst, fs::copy_options::recursive |
                           fs::copy_options::overwrite_existing,
             ec);
    if (ec) {
        if (error) *error = "deploy copy failed: " + ec.message();
        return false;
    }
    return true;
}

}  // namespace XER::Content::PipelineContainer
