#include "media/router/cast_media_provider.h"

namespace XER::Media {

namespace {

// Default media receiver app id (public Cast documentation).
constexpr const char* kDefaultMediaReceiverAppId = "CC1AD845";

// A Cast route: media control rides the media namespace; arbitrary app
// messages are delivered through the route's own channel.
class CastRoute final : public MediaRoute {
public:
    CastRoute(RouteId id, MediaSource source, MediaSink sink,
              CastChannelIO io, long media_session_id)
        : id_(id),
          source_(std::move(source)),
          sink_(std::move(sink)),
          io_(std::move(io)),
          media_session_id_(media_session_id) {}

    RouteId id() const override { return id_; }
    const MediaSource& source() const override { return source_; }
    const MediaSink& sink() const override { return sink_; }

    bool SendMessage(const std::string& message,
                     std::string* error) override {
        if (!active_) {
            if (error) *error = "route closed";
            return false;
        }
        if (!io_) return true;
        CastMessage out;
        out.source_id = "sender-0";
        out.destination_id = transport_id_.empty() ? "receiver-0"
                                                   : transport_id_;
        out.namespace_ = kCastMediaNamespace;
        out.payload_utf8 = message;
        io_(out);
        return true;
    }
    void SetMessageHandler(std::function<void(std::string)> cb) override {
        handler_ = std::move(cb);
    }
    bool active() const override { return active_; }

    void Close() { active_ = false; }
    void set_transport_id(std::string t) { transport_id_ = std::move(t); }

private:
    RouteId id_;
    MediaSource source_;
    MediaSink sink_;
    CastChannelIO io_;
    long media_session_id_;
    std::string transport_id_;
    std::function<void(std::string)> handler_;
    bool active_ = true;
};

// Minimal flat-key JSON extraction ("key":"value" / "key":number) —
// Cast payloads are machine-generated flat objects for the fields the
// session flow needs (transportId, sessionId). Full JSON parsing lives
// in XER::Helper; this reads only what the protocol handshake requires.
std::string JsonStringValue(const std::string& json,
                            const std::string& key) {
    const std::string needle = '"' + key + '"';
    auto pos = json.find(needle);
    if (pos == std::string::npos) return {};
    pos = json.find(':', pos + needle.size());
    if (pos == std::string::npos) return {};
    pos = json.find('"', pos);
    if (pos == std::string::npos) return {};
    const auto end = json.find('"', pos + 1);
    if (end == std::string::npos) return {};
    return json.substr(pos + 1, end - pos - 1);
}

// Numeric variant for bare-number fields like mediaSessionId.
long JsonNumberValue(const std::string& json, const std::string& key,
                     long fallback = 0) {
    const std::string needle = '"' + key + '"';
    auto pos = json.find(needle);
    if (pos == std::string::npos) return fallback;
    pos = json.find(':', pos + needle.size());
    if (pos == std::string::npos) return fallback;
    ++pos;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '	'))
        ++pos;
    if (pos >= json.size() ||
        (json[pos] != '-' && (json[pos] < '0' || json[pos] > '9')))
        return fallback;
    return std::stol(json.substr(pos));
}

}  // namespace

CastMediaProvider::CastMediaProvider(CastChannelIO io)
    : io_(std::move(io)) {}

MediaSink CastSinkFromMdns(const std::string& instance,
                           const std::string& host, std::uint16_t port,
                           const std::string& friendly_name) {
    MediaSink sink;
    sink.id = instance;  // stable per device (RFC 6763 instance name)
    sink.name = friendly_name.empty() ? host : friendly_name;
    sink.provider = "cast";
    return sink;
}

std::string CastMediaProvider::BuildConnectMessage() {
    return "{\"type\":\"CONNECT\"}";
}

std::string CastMediaProvider::BuildLaunchMessage(const std::string& app_id,
                                                  int request_id) {
    return "{\"type\":\"LAUNCH\",\"appId\":\"" + app_id +
           "\",\"requestId\":" + std::to_string(request_id) + "}";
}

std::string CastMediaProvider::BuildLoadMessage(
    const std::string& url, const std::string& content_type,
    int request_id) {
    return "{\"type\":\"LOAD\",\"media\":{\"contentId\":\"" + url +
           "\",\"contentType\":\"" + content_type +
           "\",\"streamType\":\"BUFFERED\"},\"autoplay\":true,"
           "\"requestId\":" +
           std::to_string(request_id) + "}";
}

std::string CastMediaProvider::BuildMediaCommand(const char* type,
                                                 int request_id,
                                                 long media_session_id) {
    return std::string("{\"type\":\"") + type +
           "\",\"mediaSessionId\":" + std::to_string(media_session_id) +
           ",\"requestId\":" + std::to_string(request_id) + "}";
}

std::string CastMediaProvider::BuildSeekCommand(double position_seconds,
                                                int request_id,
                                                long media_session_id) {
    return "{\"type\":\"SEEK\",\"currentTime\":" +
           std::to_string(position_seconds) +
           ",\"mediaSessionId\":" + std::to_string(media_session_id) +
           ",\"requestId\":" + std::to_string(request_id) + "}";
}

std::string CastMediaProvider::BuildPlayCommand(int request_id,
                                                long media_session_id) {
    return "{\"type\":\"PLAY\",\"mediaSessionId\":" +
           std::to_string(media_session_id) +
           ",\"requestId\":" + std::to_string(request_id) + "}";
}

std::string CastMediaProvider::BuildPauseCommand(int request_id,
                                                 long media_session_id) {
    return "{\"type\":\"PAUSE\",\"mediaSessionId\":" +
           std::to_string(media_session_id) +
           ",\"requestId\":" + std::to_string(request_id) + "}";
}

std::string CastMediaProvider::BuildStopCommand(int request_id,
                                                long media_session_id) {
    return "{\"type\":\"STOP\",\"mediaSessionId\":" +
           std::to_string(media_session_id) +
           ",\"requestId\":" + std::to_string(request_id) + "}";
}

std::string CastMediaProvider::BuildSetVolumeCommand(double level,
                                                     bool muted,
                                                     int request_id) {
    // Volume is a receiver-namespace command, not media — it applies to
    // the device, not the session.
    std::string json = "{\"type\":\"SET_VOLUME\",\"volume\":{";
    bool need_comma = false;
    if (level >= 0.0) {
        json += "\"level\":" + std::to_string(level);
        need_comma = true;
    }
    if (muted) {
        if (need_comma) json += ",";
        json += "\"muted\":true";
    }
    json += "},\"requestId\":" + std::to_string(request_id) + "}";
    return json;
}

bool CastMediaProvider::ParseMediaStatus(const std::string& json,
                                         MediaStatus* out) {
    // The payload shape is {"type":"MEDIA_STATUS","status":[{...}],...};
    // the first status entry carries the live playback fields.
    if (json.find("\"MEDIA_STATUS\"") == std::string::npos) return false;
    const auto array_pos = json.find("\"status\"");
    if (array_pos == std::string::npos) return false;
    const auto obj_pos = json.find('{', array_pos);
    if (obj_pos == std::string::npos) return false;
    // Extract the first object — flat-key reads are fine inside it since
    // nested objects we care about (volume) use distinct keys.
    const std::string body = json.substr(obj_pos);
    out->media_session_id = JsonNumberValue(body, "mediaSessionId");
    out->player_state = JsonStringValue(body, "playerState");
    out->current_time =
        static_cast<double>(JsonNumberValue(body, "currentTime"));
    // currentTime is a double in the protocol — the integer extractor
    // truncates; read the fractional part when present.
    const std::string needle = "\"currentTime\"";
    auto pos = body.find(needle);
    if (pos != std::string::npos) {
        pos = body.find(':', pos + needle.size());
        if (pos != std::string::npos) {
            ++pos;
            while (pos < body.size() && (body[pos] == ' ')) ++pos;
            try {
                out->current_time = std::stod(body.substr(pos));
            } catch (...) {
                // keep integer fallback
            }
        }
    }
    pos = body.find("\"duration\"");
    if (pos != std::string::npos) {
        pos = body.find(':', pos);
        if (pos != std::string::npos) {
            ++pos;
            while (pos < body.size() && body[pos] == ' ') ++pos;
            try {
                out->duration = std::stod(body.substr(pos));
            } catch (...) {
            }
        }
    }
    pos = body.find("\"level\"");
    if (pos != std::string::npos) {
        pos = body.find(':', pos);
        if (pos != std::string::npos) {
            ++pos;
            while (pos < body.size() && body[pos] == ' ') ++pos;
            try {
                out->volume_level = std::stod(body.substr(pos));
            } catch (...) {
            }
        }
    }
    out->volume_muted = body.find("\"muted\":true") != std::string::npos;
    return !out->player_state.empty();
}

std::string CastMediaProvider::TransportIdFromStatus(
    const std::string& json) {
    return JsonStringValue(json, "transportId");
}

std::vector<MediaSink> CastMediaProvider::ListSinks(const MediaSource&) {
    // Cast sinks arrive through mDNS (design doc: xer.mdns); discovery
    // is the component extension's job — the provider surfaces sinks
    // registered by it, none by default.
    return {};
}

std::unique_ptr<MediaRoute> CastMediaProvider::CreateRoute(
    const MediaSource& source, const MediaSink& sink, std::string* error) {
    if (sink.provider != name()) {
        if (error) *error = "sink not owned by cast provider";
        return nullptr;
    }
    long media_session_id = 0;
    std::string transport_id;
    if (io_) {
        // 1. CONNECT to the device.
        CastMessage connect;
        connect.source_id = "sender-0";
        connect.destination_id = "receiver-0";
        connect.namespace_ = kCastConnectionNamespace;
        connect.payload_utf8 = BuildConnectMessage();
        io_(connect);

        // 2. LAUNCH the default media receiver.
        CastMessage launch;
        launch.source_id = "sender-0";
        launch.destination_id = "receiver-0";
        launch.namespace_ = kCastReceiverNamespace;
        launch.payload_utf8 =
            BuildLaunchMessage(kDefaultMediaReceiverAppId,
                               next_request_id_++);
        const auto answers = io_(launch);
        for (const auto& answer : answers) {
            if (answer.namespace_ == kCastReceiverNamespace)
                transport_id =
                    TransportIdFromStatus(answer.payload_utf8);
        }
        if (transport_id.empty()) {
            if (error) *error = "launch failed: no transport id";
            return nullptr;
        }

        // 3. LOAD the media URL on the app transport.
        CastMessage load;
        load.source_id = "sender-0";
        load.destination_id = transport_id;
        load.namespace_ = kCastMediaNamespace;
        load.payload_utf8 = BuildLoadMessage(source.uri, "video/mp4",
                                             next_request_id_++);
        const auto load_answers = io_(load);
        for (const auto& answer : load_answers) {
            const long sid =
                JsonNumberValue(answer.payload_utf8, "mediaSessionId");
            if (sid != 0) media_session_id = sid;
        }
    }
    auto route = std::make_unique<CastRoute>(next_id_++, source, sink,
                                             io_, media_session_id);
    route->set_transport_id(transport_id);
    return route;
}

bool CastMediaProvider::TerminateRoute(RouteId, std::string*) {
    return true;
}

bool CastMediaProvider::RouteSendMessage(RouteId, const std::string&,
                                         std::string*) {
    return true;
}

}  // namespace XER::Media
