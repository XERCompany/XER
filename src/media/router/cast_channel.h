/**
 * Cast channel protocol primitives (design doc: the router component
 * extension uses xer.cast.channel for network-level interaction with
 * Cast devices).
 *
 * Wire format (Cast v2 protocol, publicly documented in the Cast
 * developer docs and wiki — developers.google.com/cast/docs/reference):
 * every message on the channel is
 *
 *   [4-byte big-endian length][protobuf CastMessage payload]
 *
 * where CastMessage = { protocol_version, source_id, destination_id,
 * namespace, payload_type, payload_utf8 | payload_binary }. XER keeps
 * the protobuf as plain fields: serialization below is the manual
 * wire-format encoding of exactly that message shape.
 */
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace XER::Media {

struct CastMessage {
    enum class PayloadType : std::uint8_t { kString, kBinary };

    std::string source_id;       // sender-xyz / receiver-0
    std::string destination_id;  // "*" for broadcast
    std::string namespace_;      // e.g. "urn:x-cast:com.google.cast.tp.connection"
    PayloadType payload_type = PayloadType::kString;
    std::string payload_utf8;
    std::vector<std::uint8_t> payload_binary;
};

// Well-known Cast v2 namespaces (public Cast protocol documentation).
inline constexpr const char* kCastConnectionNamespace =
    "urn:x-cast:com.google.cast.tp.connection";
inline constexpr const char* kCastHeartbeatNamespace =
    "urn:x-cast:com.google.cast.tp.heartbeat";
inline constexpr const char* kCastReceiverNamespace =
    "urn:x-cast:com.google.cast.receiver";
inline constexpr const char* kCastMediaNamespace =
    "urn:x-cast:com.google.cast.media";

// Serializes one message including the 4-byte length prefix.
std::vector<std::uint8_t> EncodeCastMessage(const CastMessage& msg);

// Decodes messages from the front of |buffer|; consumes exactly the
// parsed bytes. Returns the number of bytes consumed (0 when the buffer
// holds an incomplete frame, -1 on malformed input).
std::int64_t DecodeCastMessage(std::vector<std::uint8_t>& buffer,
                               CastMessage* out);

}  // namespace XER::Media
