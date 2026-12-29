#pragma once
#include <winsock2.h>
#include "content/network/socket/tcp_client_socket.h"
#include "content/network/websocket/websocket_frame_reader.h"
#include "content/network/websocket/websocket_handshake_stream.h"
#include <filesystem>
#include <fstream>

namespace XER::Surround {
class Channel {
    Network::Socket::TcpClientSocket socket_;
    std::string error_;

    bool Read(uint8_t* data, size_t size) {
        while (size) {
            int count = socket_.Read(data, size, &error_);
            if (count <= 0) return false;
            data += count;
            size -= count;
        }
        return true;
    }

   public:
    bool Open(const std::string& route) {
        wchar_t local[32768];
        auto n = GetEnvironmentVariableW(L"LOCALAPPDATA", local, 32768);
        if (!n || n >= 32768) return false;
        std::ifstream file(std::filesystem::path(local) / "XER" / "DynamicContent.endpoint");
        unsigned port;
        std::string token;
        if (!(file >> port >> token) || !port || port > 65535 || token.size() != 64 ||
            token.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos)
            return false;
        if (!socket_.Connect("127.0.0.1", static_cast<uint16_t>(port), &error_)) return false;
        DWORD timeout = 2500;
        for (int opt : {SO_RCVTIMEO, SO_SNDTIMEO})
            if (setsockopt(socket_.GetFd(), SOL_SOCKET, opt,
                           reinterpret_cast<const char*>(&timeout), sizeof(timeout)))
                return false;
        return Network::WebSocket::WebSocketHandshakeStream::DoHandshake(
            &socket_, "127.0.0.1:" + std::to_string(port), route, "", &error_, token);
    }

    // The local broker answers one request with exactly one final text frame.
    bool Exchange(const std::string& data, std::string& reply) {
        using namespace Network::WebSocket;
        WebSocketFrame request;
        request.masked = true;
        request.opcode = WebSocketOpcode::kText;
        request.payload.assign(data.begin(), data.end());
        auto bytes = EncodeFrame(request);
        for (size_t sent = 0; sent < bytes.size();) {
            int count = socket_.Write(bytes.data() + sent, bytes.size() - sent, &error_);
            if (count <= 0) return false;
            sent += count;
        }
        WebSocketFrame response;
        auto read = [this](uint8_t* p, size_t size) { return Read(p, size); };
        if (!ReadBoundedFrame(read, false, 4 * 1024 * 1024, response) || !response.fin ||
            response.opcode != WebSocketOpcode::kText)
            return false;
        reply.assign(response.payload.begin(), response.payload.end());
        return true;
    }
};
}  // namespace XER::Surround
