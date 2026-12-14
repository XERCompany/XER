/**
 * CastSystem — the full working media-routing system for Cast/DIAL
 * devices (task spec: full working system using the project's APIs).
 * Composes the protocol layers into a ready-to-use facade:
 *
 *   discovery:  net_discovery (multicast SSDP + mDNS over OS UDP)
 *   dial:       DialDiscoveryProvider  — ssdp.cc protocol layer
 *   cast:       CastMediaProvider      — cast_channel.cc wire format
 *               over CastChannelConnection — project TLS sockets
 *               (src/content/network/socket)
 *   control:    MediaRouter bookkeeping + MediaRouterDialog logic
 *
 * Usage:
 *   CastSystem system;
 *   auto sinks = system.DiscoverSinks();   // live multicast scan
 *   if (!sinks.empty()) {
 *       std::string error;
 *       auto id = system.StartRoute("https://x/v.mp4", sinks[0], &error);
 *   }
 */
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "media/router/cast_channel_connection.h"
#include "media/router/media_router.h"

namespace XER::Media {

class CastSystem {
public:
    CastSystem();
    ~CastSystem();

    // Live discovery: SSDP (DIAL) + mDNS (Cast) multicast rounds.
    // Takes a few seconds (protocol-mandated MX windows).
    std::vector<MediaSink> DiscoverSinks();

    // Creates a route to |sink| for |source_url| through the router's
    // bookkeeping. Cast sinks get a live TLS channel to the device;
    // DIAL sinks use the fling-style provider.
    RouteId StartRoute(const std::string& source_url, const MediaSink& sink,
                       std::string* error);
    bool StopRoute(RouteId route, std::string* error);
    bool SendMessage(RouteId route, const std::string& message,
                     std::string* error);

    MediaRouter& router() { return MediaRouter::Instance(); }

private:
    // Live channel per cast device host (keyed by sink id).
    std::vector<std::unique_ptr<CastChannelConnection>> connections_;
};

}  // namespace XER::Media
