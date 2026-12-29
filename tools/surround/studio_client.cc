#include "studio_client.h"
#include "channel.h"
#include <chrono>
#include <sstream>

namespace XER::Surround {
using namespace std::chrono_literals;
namespace {
void StartServer() {
    wchar_t path[32768];
    const auto length = GetModuleFileNameW(nullptr, path, 32768);
    if (!length || length >= 32768) return;
    const auto server = std::filesystem::path(path).parent_path() / "DynamicContentServer.exe";
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION info{};
    wchar_t args[] = L"DynamicContentServer.exe --auto";
    if (CreateProcessW(server.c_str(), args, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                       nullptr, &startup, &info)) {
        CloseHandle(info.hThread);
        CloseHandle(info.hProcess);
    }
}

Scene Decode(const std::string& data) {
    Scene scene;
    std::istringstream input(data);
    Json::Value root;
    input >> root;
    if (root["type"] != "scene") {
        scene.status = root["type"] == "oversize"
                           ? "Сцена больше 4 МиБ"
                           : "В VideoEditor откройте File → Surround 3D Studio";
        return scene;
    }
    scene.session = root["session"].asString();
    scene.revision = root["rev"].asUInt64();
    scene.cursor = root["time"].asDouble();
    scene.ack = root["ack"].asString();
    scene.result = root["result"].asString();
    for (const auto& row : root["clips"]) {
        Source source;
        source.id = row["id"].asString();
        source.locked = row["locked"].asBool();
        source.name = row["track"].asString() + "   " + row["name"].asString();
        source.start = row["start"].asDouble();
        source.duration = std::max(0.0, row["duration"].asDouble());
        source.rate = row["rate"].asDouble();
        source.offset = row["offset"].asDouble();
        if (ReadSpatial(row["placement"], source.placement))
            scene.sources.push_back(std::move(source));
    }
    scene.status =
        scene.sources.empty() ? "Добавьте медиа на таймлайн" : "Подключено к VideoEditor";
    return scene;
}
}  // namespace

Client::Client() : worker_([this](std::stop_token stop) { Run(stop); }) {}

void Client::Run(std::stop_token stop) {
    auto publish = [this](Scene scene) {
        std::lock_guard guard(mutex_);
        latest_ = std::move(scene);
        updated_ = true;
    };
    while (!stop.stop_requested()) {
        Channel channel;
        if (channel.Open("/xer/studio")) {
            while (!stop.stop_requested()) {
                std::string command, reply;
                {
                    std::lock_guard guard(mutex_);
                    command.swap(pending_);
                }
                if (command.empty()) command = "{}";
                if (!channel.Exchange(command, reply)) break;
                try {
                    publish(Decode(reply));
                } catch (const Json::Exception&) {
                    break;
                }
                std::this_thread::sleep_for(100ms);
            }
        } else {
            StartServer();
        }
        if (stop.stop_requested()) break;
        {
            std::lock_guard guard(mutex_);
            pending_.clear();
        }
        Scene offline;
        offline.status = "Подключение к DynamicContentServer…";
        publish(std::move(offline));
        for (int i = 0; i < 10 && !stop.stop_requested(); ++i)
            std::this_thread::sleep_for(100ms);
    }
}

bool Client::Poll(Scene& scene) {
    std::lock_guard guard(mutex_);
    if (!updated_) return false;
    updated_ = false;
    scene = std::move(latest_);
    return true;
}

void Client::Submit(const Scene& scene, const Source& source, const std::string& request) {
    Json::Value message;
    message["session"] = scene.session;
    message["rev"] = scene.revision;
    message["request"] = request;
    message["id"] = source.id;
    message["placement"] = SpatialJson(source.placement);
    std::lock_guard guard(mutex_);
    pending_ = Json::writeString(Json::StreamWriterBuilder{}, message);
}

int Probe() {
    Client client;
    Scene scene;
    auto wait = [&](std::string ack) {
        // A cold editor loads its media dependencies before publishing the first scene.
        // Once connected, keep the stricter deadline for each edit acknowledgement.
        const auto deadline = std::chrono::steady_clock::now() + (ack.empty() ? 50s : 12s);
        while (std::chrono::steady_clock::now() < deadline) {
            if (client.Poll(scene) && scene.ack == ack && !scene.sources.empty() &&
                scene.sources.front().id == "probe-audio")
                return true;
            std::this_thread::sleep_for(100ms);
        }
        return false;
    };
    if (!wait("")) return 1;
    Source source = scene.sources.front();
    source.placement.enabled = true;
    source.placement.keys = {
        {0, {-2, 0, 0}}, {.8, {-2, 0, 0}}, {1.2, {2, 0, 0}}, {2, {2, 0, 0}}};
    const auto revision = scene.revision++;
    client.Submit(scene, source, "stale");
    if (!wait("stale") || scene.result != "rejected" || scene.revision != revision) return 2;
    client.Submit(scene, source, "move");
    if (!wait("move") || scene.result != "ok" || scene.revision != revision + 1 ||
        scene.sources.front().placement.keys.size() != 4)
        return 3;
    return 0;
}
}  // namespace XER::Surround
