#pragma once

// Shared async read/write helpers for client sockets. Extracted from
// identical lambda boilerplate in ssl_client_socket.cc and
// tcp_client_socket.cc: enqueue the synchronous Read/Write on the async
// operation manager and forward (result, error) to the completion callback.

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "content/network/async/async_operation_manager.h"
#include "content/network/transport/transport_client_socket.h"

namespace XER::Network {

template <typename Socket>
inline void EnqueueReadAsync(Socket* socket, uint8_t* buf, size_t len,
                             Transport::CompletionCallback cb) {
    Async::AsyncOperationManager::Instance().Enqueue(
        [socket, buf, len, cb = std::move(cb)]() {
            std::string error;
            int result = socket->Read(buf, len, &error);
            cb(result, error);
        });
}

template <typename Socket>
inline void EnqueueWriteAsync(Socket* socket, const uint8_t* buf, size_t len,
                              Transport::CompletionCallback cb) {
    std::vector<uint8_t> data(buf, buf + len);
    Async::AsyncOperationManager::Instance().Enqueue(
        [socket, data = std::move(data), cb = std::move(cb)]() mutable {
            std::string error;
            int result = socket->Write(data.data(), data.size(), &error);
            cb(result, error);
        });
}

}  // namespace XER::Network
