/**
 * This file is part of XER, PipelineContainer subsystem.
 * Copyright (C) 2026 XER Runtime Team
 *
 * Loads pipeline.xerpipe.yaml with the real yaml-cpp library
 * (xer_sync_dev manifest dependency - full YAML 1.2: anchors,
 * flow style, multi-line scalars). CMake excludes the subsystem
 * when yaml-cpp is unavailable - see src/content/CMakeLists.txt.
 */
#include "pipeline_config.h"

#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

#if __has_include(<yaml-cpp/yaml.h>)
#  include <yaml-cpp/yaml.h>
#else
#  error "pipeline_container requires yaml-cpp (xer_sync_dev manifest)"
#endif

namespace XER::Content::PipelineContainer {

namespace {

namespace fs = std::filesystem;

EngineKind ParseEngine(const std::string& s) {
    if (s == "docker") return EngineKind::kDocker;
    if (s == "local") return EngineKind::kLocal;
    return EngineKind::kAuto;
}

MountKind ParseMountKind(const std::string& s) {
    if (s == "artifacts") return MountKind::kArtifacts;
    if (s == "cache") return MountKind::kCache;
    if (s == "custom") return MountKind::kCustom;
    return MountKind::kProject;
}

void ReadEnvMap(const YAML::Node& node,
                std::map<std::string, std::string>& out) {
    if (!node || !node.IsMap()) return;
    for (const auto& kv : node) {
        out[kv.first.as<std::string>()] = kv.second.as<std::string>();
    }
}

std::string GetString(const YAML::Node& node, const char* key,
                      const std::string& fallback = "") {
    const YAML::Node v = node[key];
    if (!v || !v.IsScalar()) return fallback;
    return v.as<std::string>();
}

int GetInt(const YAML::Node& node, const char* key, int fallback) {
    const YAML::Node v = node[key];
    if (!v) return fallback;
    try {
        return v.as<int>();
    } catch (...) {
        return fallback;
    }
}

bool GetBool(const YAML::Node& node, const char* key, bool fallback) {
    const YAML::Node v = node[key];
    if (!v) return fallback;
    try {
        return v.as<bool>();
    } catch (...) {
        return fallback;
    }
}

bool FillStep(const YAML::Node& node, StepSpec& step, std::string& err) {
    step.name = GetString(node, "name");
    step.run = GetString(node, "run");
    step.workdir = GetString(node, "workdir");
    step.timeout_sec = GetInt(node, "timeout", 0);
    step.continue_on_error = GetBool(node, "continue_on_error", false);
    ReadEnvMap(node["env"], step.env);
    if (step.run.empty()) {
        err = "step '" + step.name + "' has no run command";
        return false;
    }
    if (step.name.empty()) step.name = step.run.substr(0, 24);
    return true;
}

bool FillStage(const YAML::Node& node, StageSpec& stage,
               std::string& err) {
    stage.name = GetString(node, "name");
    stage.image = GetString(node, "image");
    stage.local = GetBool(node, "local", false);
    stage.confirm = GetBool(node, "confirm", false);
    stage.workdir = GetString(node, "workdir");
    stage.timeout_sec = GetInt(node, "timeout", 0);
    ReadEnvMap(node["env"], stage.env);

    if (stage.name.empty()) {
        err = "stage without name";
        return false;
    }
    const YAML::Node mounts = node["mounts"];
    if (mounts && mounts.IsSequence()) {
        for (const auto& m : mounts) {
            MountSpec spec;
            spec.kind = ParseMountKind(GetString(m, "type", "project"));
            spec.host_path = GetString(m, "host");
            spec.target = GetString(m, "target");
            spec.readonly = GetBool(m, "readonly", true);
            if (spec.target.empty()) {
                err = "mount in stage '" + stage.name + "' has no target";
                return false;
            }
            stage.mounts.push_back(spec);
        }
    }
    const YAML::Node steps = node["steps"];
    if (!steps || !steps.IsSequence()) {
        err = "stage '" + stage.name + "': steps must be a list";
        return false;
    }
    for (const auto& s : steps) {
        StepSpec step;
        if (!FillStep(s, step, err)) {
            err = "stage '" + stage.name + "': " + err;
            return false;
        }
        stage.steps.push_back(std::move(step));
    }
    if (stage.steps.empty()) {
        err = "stage '" + stage.name + "' has no steps";
        return false;
    }
    return true;
}

PipelineLoadResult FillSpec(const YAML::Node& root,
                            const std::string& base_dir) {
    PipelineLoadResult result;
    PipelineSpec& spec = result.spec;

    if (!root || !root.IsMap()) {
        result.error = "pipeline root must be a map";
        return result;
    }

    spec.name = GetString(root, "name", "pipeline");
    spec.version = GetInt(root, "version", 1);
    spec.run_timeout_sec = GetInt(root, "run_timeout", 3600);

    const YAML::Node proj = root["project"];
    if (proj) {
        spec.project_root = GetString(proj, "root", ".");
        spec.project_readonly = GetBool(proj, "readonly", true);
    } else {
        spec.project_root = ".";
    }

    std::error_code ec;
    fs::path root_path = fs::path(base_dir) / spec.project_root;
    root_path = fs::weakly_canonical(root_path, ec);
    spec.project_root = root_path.generic_string();

    const YAML::Node eng = root["engine"];
    if (eng) {
        spec.engine = ParseEngine(GetString(eng, "prefer", "auto"));
        spec.fallback_local = GetBool(eng, "fallback_local", true);
    }

    ReadEnvMap(root["variables"], spec.variables);

    const YAML::Node stages = root["stages"];
    if (!stages || !stages.IsSequence()) {
        result.error = "stages must be a list";
        return result;
    }
    for (const auto& st : stages) {
        StageSpec stage;
        std::string err;
        if (!FillStage(st, stage, err)) {
            result.error = err;
            return result;
        }
        spec.stages.push_back(std::move(stage));
    }

    const YAML::Node arts = root["artifacts"];
    if (arts && arts.IsSequence()) {
        for (const auto& a : arts) {
            ArtifactRule rule;
            rule.name = GetString(a, "name", "artifacts");
            rule.path = GetString(a, "path");
            rule.archive = GetBool(a, "archive", false);
            if (!rule.path.empty()) spec.artifacts.push_back(rule);
        }
    }

    const YAML::Node deploy = root["deploy"];
    if (deploy) {
        spec.deploy_target_dir = GetString(deploy, "target_dir");
    }

    result.ok = true;
    return result;
}

}  // namespace

PipelineLoadResult LoadPipelineText(const std::string& text,
                                    const std::string& base_dir) {
    PipelineLoadResult result;
    YAML::Node root;
    try {
        root = YAML::Load(text);
    } catch (const YAML::ParserException& e) {
        result.error = std::string("yaml: ") + e.what();
        return result;
    }
    result = FillSpec(root, base_dir);
    if (result.ok) {
        const std::string invalid = ValidatePipeline(result.spec);
        if (!invalid.empty()) {
            result.ok = false;
            result.error = invalid;
        }
    }
    return result;
}

PipelineLoadResult LoadPipelineFile(const std::string& path) {
    PipelineLoadResult result;
    std::error_code ec;
    fs::path fpath = fs::weakly_canonical(fs::path(path), ec);
    if (ec) fpath = fs::path(path);

    std::ifstream in(fpath, std::ios::binary);
    if (!in) {
        result.error = "cannot open " + fpath.generic_string();
        return result;
    }
    std::stringstream ss;
    ss << in.rdbuf();

    result = LoadPipelineText(ss.str(),
                              fpath.parent_path().generic_string());
    if (result.ok) result.source_file = fpath.generic_string();
    return result;
}

std::string ValidatePipeline(const PipelineSpec& spec) {
    if (spec.stages.empty()) return "pipeline has no stages";

    std::set<std::string> names;
    for (const StageSpec& stage : spec.stages) {
        if (!names.insert(stage.name).second) {
            return "duplicate stage name: " + stage.name;
        }
        for (const MountSpec& m : stage.mounts) {
            if (m.kind == MountKind::kCustom && m.host_path.empty()) {
                return "stage '" + stage.name +
                       "': custom mount requires host path";
            }
        }
        if (stage.image.empty() && !stage.local &&
            spec.engine == EngineKind::kDocker) {
            return "stage '" + stage.name +
                   "': no image and docker engine forced";
        }
    }
    return "";
}

}  // namespace XER::Content::PipelineContainer
