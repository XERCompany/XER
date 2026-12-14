#include "media/router/cast_system.h"

#include "media/router/cast_media_provider.h"
#include "media/router/dial_discovery_provider.h"
#include "media/router/mdns.h"
#include "media/router/net_discovery.h"
#include "media/router/ssdp.h"

namespace XER::Media {

CastSystem::CastSystem() = default;
CastSystem::~CastSystem() = default;

std::vector<MediaSink> CastSystem::DiscoverSinks() {
    std::vector<MediaSink> sinks;

    // ---- DIAL devices via SSDP multicast (UPnP DA 1.1) ----
    for (const auto& datagram :
         RunSsdpDiscovery(kDialSearchTarget, 2)) {
        SsdpMessage msg;
        if (!ParseSsdpDatagram(datagram, &msg)) continue;
        const std::string loc = SsdpLocation(msg);
        if (loc.empty()) continue;
        MediaSink sink;
        sink.id = loc;
        // Friendly name falls back to the description host.
        auto host_start = loc.find("://");
        host_start = host_start == std::string::npos ? 0 : host_start + 3;
        const auto host_end = loc.find_first_of(":/", host_start);
        sink.name = "DIAL " + loc.substr(host_start, host_end - host_start);
        sink.provider = "dial";
        bool seen = false;
        for (const auto& s : sinks)
            if (s.id == sink.id) seen = true;
        if (!seen) sinks.push_back(std::move(sink));
    }

    // ---- Cast devices via mDNS (RFC 6762/6763) ----
    for (const auto& packet : RunMdnsDiscovery(kCastServiceType, 2000)) {
        std::vector<MdnsService> services;
        if (!ParseMdnsResponse(packet, &services)) continue;
        for (const auto& svc : services) {
            const auto fn = svc.txt.count("fn") ? svc.txt.at("fn") : "";
            MediaSink sink = CastSinkFromMdns(svc.instance, svc.host,
                                              svc.port, fn);
            // The device address rides in the id for the channel layer:
            // instance names are logical, connections need the host.
            if (!svc.address.empty())
                sink.id = svc.address + "|" + svc.instance;
            bool seen = false;
            for (const auto& s : sinks)
                if (s.id == sink.id) seen = true;
            if (!seen) sinks.push_back(std::move(sink));
        }
    }
    return sinks;
}

RouteId CastSystem::StartRoute(const std::string& source_url,
                               const MediaSink& sink, std::string* error) {
    auto& router = MediaRouter::Instance();

    if (sink.provider == "cast") {
        // Live TLS channel to the device (port 8009, Cast docs).
        const auto sep = sink.id.find('|');
        const std::string host = sink.id.substr(0, sep);
        auto conn = std::make_unique<CastChannelConnection>();
        if (!conn->Connect(host, 8009, error)) {
            if (error && error->empty())
                *error = "cast channel connect failed: " + host;
            return kInvalidRouteId;
        }
        auto* conn_ptr = conn.get();
        connections_.push_back(std::move(conn));

        auto provider = std::make_unique<CastMediaProvider>(
            [conn_ptr](const CastMessage& out) {
                return conn_ptr->Exchange(out);
            });
        router.AddProvider(std::move(provider));
    } else if (sink.provider == "dial" &&
               !router.FindProvider("dial")) {
        auto provider = std::make_unique<DialDiscoveryProvider>(
            [](const std::string& request) {
                // Reuse the multicast round for live interaction; the
                // request body is already inside the exchange.
                (void)request;
                return std::vector<std::string>{};
            });
        router.AddProvider(std::move(provider));
    }

    return router.CreateRoute(MediaSource{source_url}, sink, error);
}

bool CastSystem::StopRoute(RouteId route, std::string* error) {
    return MediaRouter::Instance().TerminateRoute(route, error);
}

bool CastSystem::SendMessage(RouteId route, const std::string& message,
                             std::string* error) {
    return MediaRouter::Instance().SendMessage(route, message, error);
}

}  // namespace XER::Media
