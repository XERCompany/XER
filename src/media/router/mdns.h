/**
 * mDNS/DNS-SD protocol primitives for Cast sink discovery (design doc:
 * the router component extension uses xer.mdns for network-level
 * interaction with Cast devices).
 *
 * Multicast DNS (RFC 6762) runs over UDP 5353 multicast
 * 224.0.0.251; DNS-Based Service Discovery (RFC 6763) enumerates
 * service instances by querying PTR records for the service type —
 * for Cast devices the type is "_googlecast._tcp.local" (documented in
 * the Cast developer docs). Answers carry PTR -> SRV -> TXT/A chains;
 * the TXT record holds the device metadata (fn = friendly name,
 * md = model, id = device id).
 */
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace XER::Media {

inline constexpr const char* kMdnsMulticastAddress = "224.0.0.251";
inline constexpr std::uint16_t kMdnsPort = 5353;
inline constexpr const char* kCastServiceType = "_googlecast._tcp.local";

// A parsed DNS-SD service instance.
struct MdnsService {
    std::string instance;   // PTR target, e.g. "Living-Room._googlecast._tcp.local"
    std::string host;       // SRV target host
    std::uint16_t port = 0;
    std::string address;    // A-record IPv4 (dotted)
    std::map<std::string, std::string> txt;
};

// Builds an mDNS query packet for PTR records of |service_type|
// (RFC 6762 section 5/8.1: questions carry the QU bit clear for
// multicast questions; id 0, one question).
std::vector<std::uint8_t> BuildMdnsPtrQuery(const std::string& service_type);

// Parses one mDNS response packet, filling services with any complete
// or partial PTR/SRV/TXT/A information. Returns false when the packet
// is not a well-formed DNS message.
bool ParseMdnsResponse(const std::vector<std::uint8_t>& packet,
                       std::vector<MdnsService>* services);

// DNS name encoding/decoding helpers (RFC 1035 section 3.1 labels,
// RFC 6762 compression pointers).
std::vector<std::uint8_t> EncodeDnsName(const std::string& dotted);
// Reads a possibly-compressed name at |offset|; sets |next_offset| past
// the name's wire representation. Returns false on malformed input.
bool DecodeDnsName(const std::vector<std::uint8_t>& packet,
                   std::size_t offset, std::string* out,
                   std::size_t* next_offset);

}  // namespace XER::Media
