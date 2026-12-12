/**
 * This file is part of XER, PipelineContainer subsystem.
 * Copyright (C) 2026 XER Runtime Team
 */
#include "docker_engine.h"

#include <chrono>
#include <cstdlib>
#include <cstdio>
#include <sstream>
#include <thread>

#include "network/net_client.h"

#if __has_include(<jsoncpp/json/json.h>)
#  include <jsoncpp/json/json.h>
#elif __has_include(<json/json.h>)
#  include <json/json.h>
#endif

namespace XER::Content::PipelineContainer {

namespace {

int64_t NowMs() {
    return (int64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

std::string JsonToString(const Json::Value& v) {
    Json::StreamWriterBuilder wb;
    wb["indentation"] = "";
    return Json::writeString(wb, v);
}

bool ParseJson(const std::string& text, Json::Value* out) {
    Json::CharReaderBuilder rb;
    std::string errs;
    std::istringstream is(text);
    return Json::parseFromStream(rb, is, out, &errs);
}

// Decode docker non-TTY multiplexed log frames:
// [stream(1)][0][0][0][size(4 BE)][payload]. Returns the number
// of bytes consumed (an incomplete tail waits for the next call).
size_t DemuxFrames(const std::string& data, size_t offset,
                   const DockerLogCallback& on_log) {
    size_t pos = offset;
    while (pos + 8 <= data.size()) {
        const auto* hdr = reinterpret_cast<const unsigned char*>(
            data.data() + pos);
        const uint32_t size = ((uint32_t)hdr[4] << 24) |
                              ((uint32_t)hdr[5] << 16) |
                              ((uint32_t)hdr[6] << 8) | (uint32_t)hdr[7];
        if (pos + 8 + size > data.size()) break;  // incomplete frame
        if (on_log && size > 0) {
            on_log(data.substr(pos + 8, size), hdr[0] == 2);
        }
        pos += 8 + size;
    }
    return pos - offset;
}

std::string UrlEncode(const std::string& s) {
    std::string out;
    for (unsigned char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' ||
            c == '~') {
            out += (char)c;
        } else {
            char buf[4];
            std::snprintf(buf, sizeof(buf), "%%%02X", c);
            out += buf;
        }
    }
    return out;
}

}  // namespace

std::string DockerEngine::DefaultBaseUrl() {
    const char* env = std::getenv("DOCKER_HOST");
    if (env && *env) {
        std::string host = env;
        // normalize tcp://host:port into http://host:port
        if (host.rfind("tcp://", 0) == 0) {
            return "http://" + host.substr(6);
        }
        return host;
    }
    return "http://localhost:2375";
}

DockerEngine::DockerEngine(const std::string& base_url_override)
    : base_url_(base_url_override.empty() ? DefaultBaseUrl()
                                          : base_url_override),
      api_prefix_("/v1.43") {
    // strip trailing slash
    while (!base_url_.empty() && base_url_.back() == '/') {
        base_url_.pop_back();
    }
}

DockerProbe DockerEngine::Probe() const {
    DockerProbe probe;
    probe.base_url = base_url_;

    if (base_url_.rfind("npipe://", 0) == 0 ||
        base_url_.rfind("//./pipe", 0) == 0) {
        probe.error =
            "npipe transport is not supported by the XER network stack. "
            "Enable in Docker Desktop: Settings -> General -> 'Expose "
            "daemon on tcp://localhost:2375 without TLS' and set "
            "DOCKER_HOST=tcp://localhost:2375 (or leave empty - "
            "default http://localhost:2375).";
        return probe;
    }

    XER::Network::NetResponse ping =
        XER::Network::Get(base_url_ + "/_ping", 5000);
    if (!ping.ok || ping.status != 200) {
        probe.error =
            "Docker Engine API does not respond at " + base_url_ +
            "/_ping. Check that Docker Desktop is running and "
            "tcp localhost:2375 is enabled (Settings -> General), or "
            "set DOCKER_HOST. Details: " + ping.error;
        return probe;
    }

    XER::Network::NetResponse version =
        XER::Network::Get(base_url_ + "/version", 5000);
    if (version.ok && version.status == 200) {
        Json::Value root;
        if (ParseJson(version.body, &root)) {
            probe.api_version = root.get("ApiVersion", "").asString();
            probe.engine_version = root.get("Version", "").asString();
        }
    }
    probe.available = true;
    return probe;
}

bool DockerEngine::EnsureImage(const std::string& image,
                               std::string* error) {
    // already pulled locally?
    XER::Network::NetResponse inspect = XER::Network::Get(
        base_url_ + api_prefix_ + "/images/" + UrlEncode(image) + "/json",
        8000);
    if (inspect.ok && inspect.status == 200) return true;

    // pull: POST /images/create?fromImage=name&tag=tag
    std::string name = image;
    std::string tag;
    const size_t colon = image.rfind(':');
    if (colon != std::string::npos &&
        image.find('/', colon) == std::string::npos) {
        name = image.substr(0, colon);
        tag = image.substr(colon + 1);
    }
    std::string url = base_url_ + api_prefix_ +
                      "/images/create?fromImage=" + UrlEncode(name);
    if (!tag.empty()) url += "&tag=" + UrlEncode(tag);

    XER::Network::NetResponse pull =
        XER::Network::Post(url, "", {}, 600000);
    if (!pull.ok || (pull.status != 200 && pull.status != 201)) {
        if (error) {
            *error = "image pull failed for " + image + " (status " +
                     std::to_string(pull.status) + "): " +
                     pull.body.substr(0, 300);
        }
        return false;
    }
    return true;
}

std::string DockerEngine::MakeBind(const std::string& host,
                                   const std::string& target,
                                   bool readonly) {
    std::string h = host;
    // Docker Desktop accepts C:/path with forward slashes.
    for (char& c : h) {
        if (c == '\\') c = '/';
    }
    std::string bind = h + ":" + target;
    if (readonly) bind += ":ro";
    return bind;
}

bool DockerEngine::ApiCreateContainer(const RunParams& params,
                                      std::string* id_out,
                                      std::string* error) {
    Json::Value body(Json::objectValue);
    body["Image"] = params.image;
    Json::Value cmd(Json::arrayValue);
    for (const std::string& c : params.cmd) cmd.append(c);
    body["Cmd"] = cmd;
    if (!params.working_dir.empty()) body["WorkingDir"] = params.working_dir;

    Json::Value env(Json::arrayValue);
    for (const auto& kv : params.env) env.append(kv.first + "=" + kv.second);
    body["Env"] = env;

    body["Tty"] = false;
    body["OpenStdin"] = false;
    body["Labels"]["xer.pipelinecontainer"] = "run";

    Json::Value host_config(Json::objectValue);
    Json::Value binds(Json::arrayValue);
    for (const std::string& b : params.binds) binds.append(b);
    if (!params.binds.empty()) host_config["Binds"] = binds;
    host_config["NetworkMode"] = params.network_enabled ? "host" : "none";
    body["HostConfig"] = host_config;

    static unsigned long counter = 0;
    const std::string cname = params.name_prefix + "-" +
                              std::to_string(NowMs()) + "-" +
                              std::to_string(++counter);

    XER::Network::NetResponse res = XER::Network::Post(
        base_url_ + api_prefix_ + "/containers/create?name=" +
            UrlEncode(cname),
        JsonToString(body), "application/json", 30000);

    if (!res.ok || (res.status != 201 && res.status != 200)) {
        if (error) {
            *error = "container create failed (status " +
                     std::to_string(res.status) + "): " +
                     res.body.substr(0, 300);
        }
        return false;
    }
    Json::Value root;
    if (!ParseJson(res.body, &root) || !root.isMember("Id")) {
        if (error) *error = "container create: bad response json";
        return false;
    }
    *id_out = root["Id"].asString();
    return true;
}

bool DockerEngine::ApiStart(const std::string& id, std::string* error) {
    XER::Network::NetResponse res = XER::Network::Post(
        base_url_ + api_prefix_ + "/containers/" + id + "/start", "", {},
        30000);
    if (!res.ok || (res.status != 204 && res.status != 200 &&
                    res.status != 304)) {
        if (error) {
            *error = "container start failed (status " +
                     std::to_string(res.status) + "): " +
                     res.body.substr(0, 300);
        }
        return false;
    }
    return true;
}

bool DockerEngine::ApiInspect(const std::string& id, bool* running,
                              int* exit_code, std::string* error) {
    XER::Network::NetResponse res = XER::Network::Get(
        base_url_ + api_prefix_ + "/containers/" + id + "/json", 10000);
    if (!res.ok || res.status != 200) {
        if (error) *error = "inspect failed: " + res.error;
        return false;
    }
    Json::Value root;
    if (!ParseJson(res.body, &root)) {
        if (error) *error = "inspect: bad json";
        return false;
    }
    const Json::Value& state = root["State"];
    *running = state.get("Running", false).asBool();
    *exit_code = state.get("ExitCode", -1).asInt();
    return true;
}

bool DockerEngine::ApiLogs(const std::string& id, int64_t* raw_offset,
                           DockerLogCallback on_log, std::string* error) {
    // Without follow the server returns the whole accumulated log;
    // we emit only the tail past raw_offset - frame boundaries
    // stay aligned because the engine appends whole frames.
    XER::Network::NetResponse res = XER::Network::Get(
        base_url_ + api_prefix_ + "/containers/" + id +
            "/logs?stdout=true&stderr=true&follow=false",
        8000);
    if (!res.ok || res.status != 200) {
        if (error) {
            *error = "logs failed (status " + std::to_string(res.status) +
                     ")";
        }
        return false;
    }
    if ((int64_t)res.body.size() > *raw_offset) {
        const size_t consumed =
            DemuxFrames(res.body, (size_t)*raw_offset, on_log);
        *raw_offset += (int64_t)consumed;
    }
    return true;
}

void DockerEngine::ApiRemove(const std::string& id) {
    XER::Network::Fetch("DELETE",
                        base_url_ + api_prefix_ + "/containers/" + id +
                            "?force=true",
                        "", {}, 15000);
}

DockerEngine::RunOutcome DockerEngine::RunContainer(
    const RunParams& params, DockerLogCallback on_log,
    const std::atomic<bool>* cancel_flag, int64_t deadline_ms) {
    RunOutcome outcome;

    std::string error;
    std::string id;
    if (!ApiCreateContainer(params, &id, &error)) {
        outcome.error = error;
        return outcome;
    }
    if (!ApiStart(id, &error)) {
        outcome.error = error;
        ApiRemove(id);
        return outcome;
    }

    int64_t raw_offset = 0;
    bool running = true;
    int exit_code = -1;
    std::string last_poll_error;

    while (true) {
        // incremental logs
        std::string log_err;
        ApiLogs(id, &raw_offset, on_log, &log_err);

        if (!ApiInspect(id, &running, &exit_code, &error)) {
            last_poll_error = error;
            // a transport error is not necessarily fatal - the engine
            // may have restarted; give the loop another chance.
        }
        if (!running) break;

        if (cancel_flag && cancel_flag->load()) {
            outcome.cancelled = true;
            break;
        }
        if (deadline_ms > 0 && NowMs() > deadline_ms) {
            outcome.error = "timeout";
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }

    // final portion of logs
    std::string log_err;
    ApiLogs(id, &raw_offset, on_log, &log_err);

    if (outcome.cancelled || outcome.error == "timeout") {
        ApiRemove(id);  // force - kills and removes
        if (outcome.error.empty()) outcome.error = "cancelled";
        return outcome;
    }

    ApiRemove(id);
    outcome.exit_code = exit_code;
    outcome.ok = true;
    if (!last_poll_error.empty() && exit_code == -1) {
        outcome.error = last_poll_error;
        outcome.ok = false;
    }
    return outcome;
}

}  // namespace XER::Content::PipelineContainer
