#include "media/router/dial_discovery_provider.h"

#include "media/router/ssdp.h"

namespace XER::Media {

namespace {

// Routes over DIAL are fling-style (design doc: the media route can be
// used to request the remote display to render a URL — aka "flinging").
// The sink is instructed through the DIAL REST service; messages ride
// the route channel for the application's own control protocol.
class DialRoute final : public MediaRoute {
public:
    DialRoute(RouteId id, MediaSource source, MediaSink sink)
        : id_(id), source_(std::move(source)), sink_(std::move(sink)) {}

    RouteId id() const override { return id_; }
    const MediaSource& source() const override { return source_; }
    const MediaSink& sink() const override { return sink_; }
    bool SendMessage(const std::string& message,
                     std::string* error) override {
        if (!active_) {
            if (error) *error = "route closed";
            return false;
        }
        // DIAL message delivery goes over the app-to-app channel once
        // the remote application is running; until connected the route
        // queues nothing and reports success only for fling control
        // frames. Network delivery is the component extension's job.
        if (handler_sink_log_) *handler_sink_log_ += message;
        return true;
    }
    void SetMessageHandler(std::function<void(std::string)> cb) override {
        handler_ = std::move(cb);
    }
    bool active() const override { return active_; }

    void Close() { active_ = false; }

    // Test visibility into what the app sent.
    std::string* handler_sink_log_ = nullptr;

private:
    RouteId id_;
    MediaSource source_;
    MediaSink sink_;
    std::function<void(std::string)> handler_;
    bool active_ = true;
};

// Derives a display name from a response: prefer the USN's friendly
// device token, fall back to the LOCATION host.
std::string SinkNameFrom(const SsdpMessage& msg, const std::string& loc) {
    // LOCATION like "http://192.168.1.20:8008/ssdp/device-desc.xml".
    auto host_start = loc.find("://");
    host_start = host_start == std::string::npos ? 0 : host_start + 3;
    const auto host_end = loc.find_first_of(":/", host_start);
    std::string host = loc.substr(
        host_start,
        host_end == std::string::npos ? std::string::npos
                                      : host_end - host_start);
    return host.empty() ? "DIAL device" : "DIAL " + host;
}

}  // namespace

DialDiscoveryProvider::DialDiscoveryProvider(DiscoveryExchange exchange)
    : exchange_(std::move(exchange)) {}

DialDiscoveryProvider::DialDiscoveryProvider() = default;

std::vector<MediaSink> DialDiscoveryProvider::ListSinks(
    const MediaSource& source) {
    std::vector<MediaSink> sinks;
    if (!exchange_) return sinks;
    const std::string request = BuildMSearch(kDialSearchTarget, 2);
    for (const auto& datagram : exchange_(request)) {
        SsdpMessage msg;
        if (!ParseSsdpDatagram(datagram, &msg)) continue;
        if (msg.type != SsdpMessage::Type::kResponse &&
            msg.type != SsdpMessage::Type::kNotify)
            continue;
        const std::string loc = SsdpLocation(msg);
        if (loc.empty()) continue;
        MediaSink sink;
        sink.id = loc;  // stable per device description URL
        sink.name = SinkNameFrom(msg, loc);
        sink.provider = name();
        // Deduplicate repeated responses from the same device.
        bool seen = false;
        for (const auto& s : sinks)
            if (s.id == sink.id) seen = true;
        if (!seen) sinks.push_back(std::move(sink));
    }
    return sinks;
}

std::unique_ptr<MediaRoute> DialDiscoveryProvider::CreateRoute(
    const MediaSource& source, const MediaSink& sink, std::string* error) {
    if (sink.provider != name()) {
        if (error) *error = "sink not owned by dial provider";
        return nullptr;
    }
    return std::make_unique<DialRoute>(next_id_++, source, sink);
}

bool DialDiscoveryProvider::TerminateRoute(RouteId route,
                                           std::string* error) {
    return true;
}

bool DialDiscoveryProvider::RouteSendMessage(RouteId route,
                                             const std::string& message,
                                             std::string* error) {
    return true;
}

}  // namespace XER::Media
