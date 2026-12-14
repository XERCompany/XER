/**
 * CastChannelConnection — live Cast v2 channel over the project's TLS
 * socket API (src/content/network/socket/ssl_client_socket). Cast
 * devices terminate TLS on TCP port 8009 (documented in the Cast
 * developer docs); the connection carries length-prefixed CastMessages
 * in both directions.
 *
 * The synchronous request/answer model matches CastMediaProvider's
 * CastChannelIO injection point, so this is the production transport
 * behind the media-session provider.
 */
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "media/router/cast_channel.h"

namespace XER::Media {

class CastChannelConnection {
public:
    CastChannelConnection();
    ~CastChannelConnection();

    // Connects TLS to host:8009.
    bool Connect(const std::string& host, std::uint16_t port,
                 std::string* error);
    void Close();
    bool connected() const;

    // Writes one framed message.
    bool Send(const CastMessage& msg, std::string* error);
    // Reads one framed message (blocking).
    bool Receive(CastMessage* msg, std::string* error);

    // CastChannelIO-shaped adapter: send, then drain answers until the
    // first message on the same namespace arrives (Cast answers are
    // prompt for control-plane commands).
    std::vector<CastMessage> Exchange(const CastMessage& outbound);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace XER::Media
