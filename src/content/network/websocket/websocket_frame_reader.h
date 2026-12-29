#pragma once
#include "websocket_frame.h"
#include <algorithm>

namespace XER::Network::WebSocket {
// Reader must consume exactly the requested bytes. Reject oversized frames
// before allocating a payload and enforce the mask for the receiving role.
template <class Reader>
bool ReadBoundedFrame(Reader receive, bool masked, size_t limit, WebSocketFrame& out) {
    uint8_t h[10];
    if (!receive(h, 2) || bool(h[1] & 128) != masked || (h[0] & 112)) return false;
    size_t len = h[1] & 127, ext = len == 126 ? 2 : len == 127 ? 8 : 0;
    if (ext) {
        if (!receive(h + 2, ext)) return false;
        len = 0;
        for (size_t i = 0; i < ext; i++) {
            len = len * 256 + h[2 + i];
            if (len > limit) return false;
        }
        if (len < (ext == 2 ? 126u : 65536u)) return false;
    }
    if ((h[0] & 8) && (!(h[0] & 128) || len > 125)) return false;
    if (len > limit) return false;
    const size_t body = (masked ? 4 : 0) + len;
    std::vector<uint8_t> bytes(2 + ext + body);
    std::copy_n(h, 2 + ext, bytes.begin());
    return receive(bytes.data() + 2 + ext, body) &&
           DecodeFrame(bytes.data(), bytes.size(), &out) == bytes.size();
}

}  // namespace XER::Network::WebSocket
