#pragma once

// Shared socket error-string helper for network transport code. Extracted
// from copy-pasted implementations in socket_stream.cc and
// transport_network_session.cc. Windows-only path (the POSIX side uses
// strerror directly).

#ifdef _WIN32

#include <string>
#include <windows.h>

namespace XER::Content::Network {

inline std::string ErrnoStr(int e) {
    char buf[256];
    FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                   nullptr, static_cast<DWORD>(e), 0, buf, sizeof(buf), nullptr);
    return std::string(buf);
}

}  // namespace XER::Content::Network

#endif  // _WIN32
