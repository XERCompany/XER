/**
 * NetDiscovery — real multicast transports for the router's discovery
 * providers (design doc: network-level interaction with Cast and DIAL
 * devices). Uses the OS UDP multicast facilities directly; unicast UDP
 * in the project goes through src/content/network/socket, and this
 * module is the multicast companion for the media router.
 *
 *   RunSsdpDiscovery — broadcasts M-SEARCH to 239.255.255.250:1900 and
 *                      collects response datagrams for |mx_seconds|
 *   RunMdnsDiscovery — sends the PTR query to 224.0.0.251:5353 and
 *                      collects response packets
 *
 * Both return raw datagrams; parsing lives in ssdp.cc / mdns.cc.
 */
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace XER::Media {

// Runs one SSDP discovery round (MX window in seconds, typically 2-3).
// Returns the response datagrams received within the window.
std::vector<std::string> RunSsdpDiscovery(const std::string& search_target,
                                          int mx_seconds);

// Runs one mDNS query round for |service_type| (e.g.
// _googlecast._tcp.local), collecting packets for |window_ms|.
std::vector<std::vector<std::uint8_t>> RunMdnsDiscovery(
    const std::string& service_type, int window_ms);

}  // namespace XER::Media
