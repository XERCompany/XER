/**
 * RtmpSocketTransport — RtmpTransport over the project's socket API
 * (src/content/network/socket). Plain RTMP uses TcpClientSocket with
 * SocketStream buffering; RTMPS (RTMP over TLS — required by YouTube
 * and most modern ingest endpoints) uses SslClientSocket with direct
 * SSL_read/SSL_write, since TLS bytes cannot bypass the SSL layer.
 */
#pragma once

#include <memory>
#include <string>

#include "content/network/socket/socket_stream.h"
#include "content/network/socket/ssl_client_socket.h"
#include "content/network/socket/tcp_client_socket.h"
#include "content/streamer_rtmp/rtmp_session.h"

namespace XER::Content::StreamerRtmp {

class RtmpSocketTransport final : public RtmpTransport {
public:
    RtmpSocketTransport() = default;

    // |use_tls|: RTMPS (rtmps:// urls, port 443 typically).
    bool Connect(const std::string& host, std::uint16_t port,
                 std::string* error, bool use_tls = false) {
        if (use_tls) {
            tls_socket_ =
                std::make_unique<XER::Network::Socket::SslClientSocket>();
            tls_socket_->SetSniHostname(host);
            if (!tls_socket_->Connect(host, port, error)) return false;
            tls_ = true;
            return true;
        }
        socket_ = std::make_unique<XER::Network::Socket::TcpClientSocket>();
        if (!socket_->Connect(host, port, error)) return false;
        stream_ = std::make_unique<XER::Network::Socket::SocketStream>(
            socket_->GetFd());
        return true;
    }

    bool WriteAll(const std::uint8_t* data, std::size_t len,
                  std::string* error) override {
        if (tls_) {
            if (!tls_socket_) {
                if (error) *error = "not connected";
                return false;
            }
            std::size_t off = 0;
            while (off < len) {
                const int n = tls_socket_->Write(data + off, len - off, error);
                if (n <= 0) return false;
                off += static_cast<std::size_t>(n);
            }
            return true;
        }
        if (!stream_) {
            if (error) *error = "not connected";
            return false;
        }
        return stream_->WriteAll(data, len, error);
    }

    bool ReadExact(std::vector<std::uint8_t>* out, std::size_t n,
                   std::string* error) override {
        if (tls_) {
            if (!tls_socket_) {
                if (error) *error = "not connected";
                return false;
            }
            out->resize(n);
            std::size_t off = 0;
            while (off < n) {
                const int got =
                    tls_socket_->Read(out->data() + off, n - off, error);
                if (got <= 0) return false;
                off += static_cast<std::size_t>(got);
            }
            return true;
        }
        if (!stream_) {
            if (error) *error = "not connected";
            return false;
        }
        return stream_->ReadExact(out, n, error);
    }

private:
    std::unique_ptr<XER::Network::Socket::TcpClientSocket> socket_;
    std::unique_ptr<XER::Network::Socket::SslClientSocket> tls_socket_;
    std::unique_ptr<XER::Network::Socket::SocketStream> stream_;
    bool tls_ = false;
};

}  // namespace XER::Content::StreamerRtmp
