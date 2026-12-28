#include "surround_link.h"
#include "spatial_placement.h"
#include "timeline_history.h"
#include "helper/path_utils.h"
#include <windows.h>
#include "../../surround/channel.h"
#include <shellapi.h>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>
#include <unordered_set>

namespace XER::VideoEditor::Ui2 {
namespace {
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
namespace fs = std::filesystem;
class MoveSource final : public Command {
    std::string id_;
    SpatialPlacement previous_, next_;
    bool Set(Project& p, const SpatialPlacement& value) {
        Clip* c = FindClip(p, id_);
        if (!c) return false;
        c->spatial = value;
        return true;
    }

   public:
    MoveSource(const Clip& clip, SpatialPlacement next)
        : id_(clip.id), previous_(clip.spatial), next_(std::move(next)) {}
    bool Apply(Project& p) override {
        return Set(p, next_);
    }
    bool Revert(Project& p) override {
        return Set(p, previous_);
    }
    std::string Label() const override {
        return "Surround 3D position";
    }
};

std::string Encode(const Json::Value& data) {
    Json::StreamWriterBuilder writer;
    writer["indentation"] = "";
    return Json::writeString(writer, data);
}
std::string Sources(const Project& p) {
    Json::Value array(Json::arrayValue);
    std::unordered_set<std::string> linked;
    for (const auto& c : p.clips) {
        auto track = FindTrack(p, c.track);
        if (track && track->kind == TrackKind::Audio && !c.link_group.empty())
            linked.insert(c.link_group);
    }
    for (const auto& c : p.clips) {
        const auto* track = FindTrack(p, c.track);
        if (!track || c.source.kind != SourceKind::Media || c.source_path.empty() ||
            c.is_adjustment || !c.compound.empty() ||
            (track->kind == TrackKind::Video && linked.contains(c.link_group)))
            continue;
        Json::Value item;
        item["id"] = c.id;
        item["name"] = c.name.empty()
                           ? XER::Helper::Path::ToUtf8(
                                 XER::Helper::Path::FromUtf8(c.source_path).filename())
                           : c.name;
        item["track"] = track->name;
        item["locked"] = track->locked;
        item["start"] = c.timeline_start;
        item["duration"] = c.duration;
        item["rate"] = c.playback_rate;
        item["offset"] = c.in_point;
        item["placement"] = SpatialJson(c.spatial);
        array.append(std::move(item));
    }
    return Encode(array);
}
}  // namespace

struct SurroundLink::State {
    std::mutex mutex;
    std::string outgoing, incoming;
    std::atomic<bool> stop{false}, connected{false};
    bool online = false;
    std::string cached, ack, result;
    unsigned long long cachedRev = 0;
    Clock::time_point next{};
    const std::string session = std::to_string(GetCurrentProcessId()) + "-" +
                                std::to_string(Clock::now().time_since_epoch().count());
    std::thread worker;
    State()
        : worker([this] {
              while (!stop) {
                  Connect();
                  connected = false;
                  for (int i = 0; i < 10 && !stop; ++i) std::this_thread::sleep_for(50ms);
              }
          }) {}
    ~State() {
        stop = true;
        worker.join();
    }

    void Connect() {
        XER::Surround::Channel channel;
        if (!channel.Open(L"/xer/video")) return;
        connected = true;
        while (!stop) {
            std::string data;
            {
                std::lock_guard guard(mutex);
                if (incoming.empty()) data = outgoing;
            }
            if (!data.empty()) {
                std::string reply;
                if (!channel.Exchange(data, reply)) return;
                if (reply != "{}") {
                    std::lock_guard guard(mutex);
                    incoming = std::move(reply);
                }
            }
            std::this_thread::sleep_for(75ms);
        }
    }
};

SurroundLink::SurroundLink() : state_(std::make_unique<State>()) {}
SurroundLink::~SurroundLink() = default;
bool SurroundLink::Pump(Project& p, TimelineHistory& history, unsigned long long rev,
                        double time, std::string& status) {
    State& s = *state_;
    if (Clock::now() < s.next) return false;
    s.next = Clock::now() + 75ms;
    const bool online = s.connected.load();
    if (online != s.online) {
        s.online = online;
        status = online ? "Surround 3D connected" : "Surround 3D reconnecting";
    }
    std::string request;
    {
        std::lock_guard guard(s.mutex);
        request.swap(s.incoming);
    }
    bool changed = false;
    if (!request.empty()) {
        Json::CharReaderBuilder parser;
        parser["stackLimit"] = 32;
        Json::Value msg;
        std::string error;
        try {
            std::unique_ptr<Json::CharReader> reader(parser.newCharReader());
            if (reader->parse(request.data(), request.data() + request.size(), &msg, &error) &&
                msg.isObject() && msg["request"].isString() && msg["id"].isString() &&
                msg["session"].isString() && msg["session"].asString() == s.session) {
                s.ack = msg["request"].asString();
                const Clip* c = FindClip(p, msg["id"].asString());
                const Track* track = c ? FindTrack(p, c->track) : nullptr;
                SpatialPlacement value;
                if (msg["rev"].isUInt64() && msg["rev"].asUInt64() == rev && track &&
                    !track->locked && c->source.kind == SourceKind::Media &&
                    !c->source_path.empty() && ReadSpatial(msg["placement"], value))
                    changed =
                        history.Execute(std::make_unique<MoveSource>(*c, std::move(value)));
                s.result = changed ? "ok" : "rejected";
                status =
                    changed ? "Surround 3D updated" : "Surround 3D: stale edit or locked track";
            }
        } catch (const std::exception&) {
            status = "Invalid Surround 3D message";
        }
    }
    if (s.cached.empty() || s.cachedRev != rev || changed) {
        s.cached = Sources(p);
        s.cachedRev = rev + (changed ? 1 : 0);
    }
    Json::Value meta;
    meta["type"] = "scene";
    meta["session"] = s.session;
    meta["rev"] = Json::UInt64(s.cachedRev);
    meta["time"] = time;
    meta["ack"] = s.ack;
    meta["result"] = s.result;
    auto data = Encode(meta);
    data.pop_back();
    data += ",\"clips\":" + s.cached + "}";
    if (data.size() > 4 * 1024 * 1024) {
        data = R"({"type":"oversize"})";
        status = "Surround 3D: scene exceeds 4 MiB";
    }
    std::lock_guard guard(s.mutex);
    s.outgoing = std::move(data);
    return changed;
}
bool LaunchSurround() {
    wchar_t exe[32768];
    auto len = GetModuleFileNameW(nullptr, exe, 32768);
    if (!len || len >= 32768) return false;
    auto dir = fs::path(exe).parent_path();
    return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open",
                                                   (dir / L"Surround3DStudio.exe").c_str(),
                                                   nullptr, dir.c_str(), SW_SHOWNORMAL)) > 32;
}
}  // namespace XER::VideoEditor::Ui2
