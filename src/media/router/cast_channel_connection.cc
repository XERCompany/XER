#include "media/router/cast_channel_connection.h"

#include "content/network/socket/ssl_client_socket.h"

namespace XER::Media {

struct CastChannelConnection::Impl {
    XER::Network::Socket::SslClientSocket socket;
    // Stream reassembly buffer for the length-prefixed frames.
    std::vector<std::uint8_t> pending;
    bool connected = false;
};

CastChannelConnection::CastChannelConnection()
    : impl_(std::make_unique<Impl>()) {}
CastChannelConnection::~CastChannelConnection() = default;

bool CastChannelConnection::Connect(const std::string& host,
                                    std::uint16_t port, std::string* error) {
    if (!impl_->socket.Connect(host, port, error)) return false;
    impl_->connected = true;
    return true;
}

void CastChannelConnection::Close() {
    impl_->socket.Disconnect();
    impl_->connected = false;
}

bool CastChannelConnection::connected() const { return impl_->connected; }

bool CastChannelConnection::Send(const CastMessage& msg, std::string* error) {
    if (!impl_->connected) {
        if (error) *error = "not connected";
        return false;
    }
    const auto frame = EncodeCastMessage(msg);
    std::size_t off = 0;
    while (off < frame.size()) {
        const int n = impl_->socket.Write(frame.data() + off,
                                          frame.size() - off, error);
        if (n <= 0) return false;
        off += static_cast<std::size_t>(n);
    }
    return true;
}

bool CastChannelConnection::Receive(CastMessage* msg, std::string* error) {
    if (!impl_->connected) {
        if (error) *error = "not connected";
        return false;
    }
    // Drain the reassembly buffer first; otherwise block on the socket.
    for (int guard = 0; guard < 4096; ++guard) {
        std::vector<std::uint8_t> copy = impl_->pending;
        const std::int64_t used = DecodeCastMessage(copy, msg);
        if (used < 0) {
            if (error) *error = "malformed cast frame";
            return false;
        }
        if (used > 0) {
            impl_->pending.erase(impl_->pending.begin(),
                                 impl_->pending.begin() + used);
            return true;
        }
        std::uint8_t buf[4096];
        const int n = impl_->socket.Read(buf, sizeof(buf), error);
        if (n <= 0) return false;
        impl_->pending.insert(impl_->pending.end(), buf, buf + n);
    }
    if (error) *error = "frame assembly budget exceeded";
    return false;
}

std::vector<CastMessage> CastChannelConnection::Exchange(
    const CastMessage& outbound) {
    std::vector<CastMessage> answers;
    std::string error;
    if (!Send(outbound, &error)) return answers;
    // Control-plane commands answer on the same namespace; heartbeat
    // noise is skipped. Two answers max covers STATUS + confirmation.
    for (int i = 0; i < 4; ++i) {
        CastMessage answer;
        if (!Receive(&answer, &error)) break;
        answers.push_back(answer);
        if (answer.namespace_ == outbound.namespace_ &&
            answer.namespace_ != kCastHeartbeatNamespace)
            break;
    }
    return answers;
}

}  // namespace XER::Media
