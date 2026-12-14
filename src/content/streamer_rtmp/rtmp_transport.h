/**
 * RtmpSocketTransport — RtmpTransport over the project's socket API
 * (src/content/network/socket): TcpClientSocket for the connection,
 * SocketStream for buffered exact reads. RTMPS uses the scheme factory
 * (CreateSocketForScheme) the same way the rest of the network stack
 * does.
 */
#pragma once

#include <memory>
#include <string>

#include "content/network/socket/socket_stream.h"
#include "content/network/socket/tcp_client_socket.h"
#include "content/streamer_rtmp/rtmp_session.h"

namespace XER::Content::StreamerRtmp {

class RtmpSocketTransport final : public RtmpTransport {
public:
    RtmpSocketTransport() = default;

    bool Connect(const std::string& host, std::uint16_t port,
                 std::string* error) {
        socket_ = std::make_unique<XER::Network::Socket::TcpClientSocket>();
        if (!socket_->Connect(host, port, error)) return false;
        stream_ = std::make_unique<XER::Network::Socket::SocketStream>(
            socket_->GetFd());
        return true;
    }

    bool WriteAll(const std::uint8_t* data, std::size_t len,
                  std::string* error) override {
        if (!stream_) {
            if (error) *error = "not connected";
            return false;
        }
        return stream_->WriteAll(data, len, error);
    }

    bool ReadExact(std::vector<std::uint8_t>* out, std::size_t n,
                   std::string* error) override {
        if (!stream_) {
            if (error) *error = "not connected";
            return false;
        }
        return stream_->ReadExact(out, n, error);
    }

private:
    std::unique_ptr<XER::Network::Socket::TcpClientSocket> socket_;
    std::unique_ptr<XER::Network::Socket::SocketStream> stream_;
};

}  // namespace XER::Content::StreamerRtmp
