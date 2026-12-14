/**
 * This file is part of XER, PipelineContainer subsystem.
 * Copyright (C) 2026 XER Runtime Team
 *
 * DockerEngine ("XER Harbor") — Docker Engine API client built on the
 * project network facade (XER::Network::Fetch/Post, net_client).
 * The only container backend of the subsystem: the engine HTTP API on
 * localhost (http://localhost:2375 or DOCKER_HOST). The docker CLI is
 * never invoked; podman/other engines are not supported.
 *
 * Windows prerequisite: Docker Desktop -> Settings -> General ->
 * "Expose daemon on tcp://localhost:2375 without TLS", or the
 * DOCKER_HOST=tcp://localhost:2375 environment variable. Details and
 * security boundaries are in the subsystem README.md.
 */
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "pipeline_types.h"

namespace XER::Content::PipelineContainer {

struct DockerProbe {
    bool available = false;
    std::string api_version;   // engine API version, e.g. "1.47"
    std::string engine_version;
    std::string base_url;      // normalized http(s) base
    std::string error;         // user-facing instructions when unavailable
};

// Incremental container log output: is_stderr=false means stdout.
using DockerLogCallback =
    std::function<void(const std::string& chunk, bool is_stderr)>;

class DockerEngine {
public:
    // Empty base_url_override -> DOCKER_HOST env -> http://localhost:2375.
    // npipe:// hosts are not supported by the project transport — probe
    // returns an error with instructions to switch to tcp localhost.
    explicit DockerEngine(const std::string& base_url_override = "");

    // GET /_ping + /version. available=true only when the engine answers.
    DockerProbe Probe() const;

    // POST /images/create — pulls the image unless present locally.
    bool EnsureImage(const std::string& image, std::string* error);

    struct RunParams {
        std::string image;
        std::vector<std::string> cmd;           // e.g. {"sh","-c","..."}
        std::string working_dir;
        std::map<std::string, std::string> env;
        std::vector<std::string> binds;         // "host:target[:ro]"
        bool network_enabled = false;           // false -> NetworkMode none
        std::string name_prefix = "xerpipe";    // container label+name prefix
    };

    struct RunOutcome {
        bool ok = false;             // container reached an exit state
        int exit_code = -1;
        std::string error;           // transport/API failure text
        bool cancelled = false;
    };

    // Full lifecycle of one step: create -> start -> poll inspect+logs
    // (incrementally, demuxing multiplexed frames) -> remove. Blocking;
    // a set cancel_flag kills the container (DELETE force).
    // deadline_ms>0 enforces a timeout (outcome.error = "timeout").
    RunOutcome RunContainer(
        const RunParams& params,
        DockerLogCallback on_log,
        const std::atomic<bool>* cancel_flag,
        int64_t deadline_ms);

    // Builds a bind spec "host:target[:ro]"; Windows host paths are
    // normalized to forward slashes (Docker Desktop accepts C:/a/b).
    static std::string MakeBind(const std::string& host,
                                const std::string& target,
                                bool readonly);

    static std::string DefaultBaseUrl();

private:
    std::string base_url_;
    std::string api_prefix_;  // "/v1.43"

    bool ApiCreateContainer(const RunParams& params, std::string* id_out,
                            std::string* error);
    bool ApiStart(const std::string& id, std::string* error);
    // running/exit_code from inspect; false on transport failure.
    bool ApiInspect(const std::string& id, bool* running, int* exit_code,
                    std::string* error);
    // Incremental logs: raw_offset is the byte offset into the
    // multiplexed stream reused across polls; frames are demuxed
    // (8-byte non-TTY headers).
    bool ApiLogs(const std::string& id, int64_t* raw_offset,
                 DockerLogCallback on_log, std::string* error);
    void ApiRemove(const std::string& id);
};

}  // namespace XER::Content::PipelineContainer
