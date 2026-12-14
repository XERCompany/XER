/**
 * SSDP protocol primitives for DIAL/Cast sink discovery (design doc:
 * the router component extension uses xer.mdns / xer.dial for
 * network-level interaction with devices). This is the protocol layer
 * only — socket I/O is injected so the message logic stays testable.
 *
 * SSDP (UPnP Device Architecture, section 1): discovery happens over
 * UDP multicast 239.255.255.250:1900 with M-SEARCH requests; devices
 * answer with NOTIFY-style HTTP/1.1 200 OK datagrams carrying a
 * LOCATION header pointing at the device description URL. DIAL (the
 * DIscovery And Launch protocol) devices are found with the search
 * target "urn:dial-multiscreen-org:service:dial:1".
 */
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace XER::Media {

// Well-known SSDP constants (UPnP DA 1.1 / RFC chapter 1.3.2).
inline constexpr const char* kSsdpMulticastAddress = "239.255.255.250";
inline constexpr std::uint16_t kSsdpPort = 1900;
inline constexpr const char* kDialSearchTarget =
    "urn:dial-multiscreen-org:service:dial:1";

struct SsdpMessage {
    // M-SEARCH request, NOTIFY, or a 200-OK response.
    enum class Type : std::uint8_t { kMSearch, kNotify, kResponse };
    Type type = Type::kResponse;
    // Case-insensitive-ish header store; keys are stored lowercase.
    std::map<std::string, std::string> headers;

    const std::string* Header(const std::string& lowercase_name) const {
        const auto it = headers.find(lowercase_name);
        return it == headers.end() ? nullptr : &it->second;
    }
};

// Builds an M-SEARCH request datagram (UPnP DA 1.1 section 1.3.2):
//   M-SEARCH * HTTP/1.1
//   HOST: 239.255.255.250:1900
//   MAN: "ssdp:discover"
//   MX: <mx>
//   ST: <search_target>
std::string BuildMSearch(const std::string& search_target, int mx_seconds);

// Parses one SSDP datagram. Returns false on malformed input. SSDP is
// HTTP/1.1-like but without a body; lines end in CRLF.
bool ParseSsdpDatagram(const std::string& datagram, SsdpMessage* out);

// Extracts the LOCATION header (device description URL) when present.
inline std::string SsdpLocation(const SsdpMessage& msg) {
    if (const std::string* loc = msg.Header("location")) return *loc;
    return {};
}

}  // namespace XER::Media
