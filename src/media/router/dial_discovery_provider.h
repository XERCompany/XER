/**
 * DialDiscoveryProvider — MediaRouteProvider for DIAL devices found
 * through SSDP (design doc: the router component extension implements
 * network-level interaction with Cast and DIAL devices through
 * xer.dial / xer.mdns). The network exchange is injected as a
 * DatagramIO so the discovery logic is testable without multicast
 * hardware.
 *
 * Discovery flow (UPnP DA 1.1 + DIAL 2.2.1):
 *   1. send an M-SEARCH for the DIAL search target
 *   2. collect 200-OK responses within the MX window
 *   3. each response's LOCATION is the device description URL; the
 *      friendly name is taken from the response headers when present
 *      (SERVER/USN identify the device), or the host part of LOCATION.
 */
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "media/router/media_route_provider.h"

namespace XER::Media {

// Injected transport: sends one datagram to the SSDP multicast group
// and returns all response datagrams received within the MX window.
using DiscoveryExchange =
    std::function<std::vector<std::string>(const std::string& request)>;

class DialDiscoveryProvider final : public MediaRouteProvider {
public:
    explicit DialDiscoveryProvider(DiscoveryExchange exchange);
    // Testing/demo constructor: discovery with no transport yields the
    // empty sink set.
    DialDiscoveryProvider();

    std::string name() const override { return "dial"; }

    std::vector<MediaSink> ListSinks(const MediaSource& source) override;
    std::unique_ptr<MediaRoute> CreateRoute(const MediaSource& source,
                                            const MediaSink& sink,
                                            std::string* error) override;
    bool TerminateRoute(RouteId route, std::string* error) override;
    bool RouteSendMessage(RouteId route, const std::string& message,
                          std::string* error) override;

private:
    DiscoveryExchange exchange_;
    std::uint64_t next_id_ = 1;
};

}  // namespace XER::Media
