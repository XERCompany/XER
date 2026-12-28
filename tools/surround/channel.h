#pragma once

#include <windows.h>
#include <winhttp.h>
#include <filesystem>
#include <fstream>
#include <string>

namespace XER::Surround {
struct Http {
    HINTERNET handle = nullptr;
    explicit Http(HINTERNET value = nullptr) : handle(value) {}
    Http(const Http&) = delete;
    Http& operator=(const Http&) = delete;
    ~Http() {
        if (handle) WinHttpCloseHandle(handle);
    }
    operator HINTERNET() const {
        return handle;
    }
};

// One instance per connection. Handles close in reverse order on the worker.
class Channel {
    Http api, host, socket;

   public:
    bool Open(const wchar_t* route) {
        namespace fs = std::filesystem;
        wchar_t local[32768];
        auto n = GetEnvironmentVariableW(L"LOCALAPPDATA", local, 32768);
        if (!n || n >= 32768) return false;
        std::ifstream file(fs::path(local) / "XER" / "DynamicContent.endpoint");
        unsigned port;
        std::string token;
        if (!(file >> port >> token) || port == 0 || port > 65535 || token.size() != 64 ||
            token.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos)
            return false;
        api.handle =
            WinHttpOpen(L"XER-Surround", WINHTTP_ACCESS_TYPE_NO_PROXY, nullptr, nullptr, 0);
        if (!api) return false;
        WinHttpSetTimeouts(api, 1000, 1000, 1000, 1500);
        host.handle = WinHttpConnect(api, L"127.0.0.1", static_cast<INTERNET_PORT>(port), 0);
        if (!host) return false;
        Http request{WinHttpOpenRequest(host, L"GET", route, nullptr, nullptr, nullptr, 0)};
        if (!request) return false;
        DWORD redirect = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        if (!WinHttpSetOption(request, WINHTTP_OPTION_REDIRECT_POLICY, &redirect,
                              sizeof(redirect)) ||
            !WinHttpSetOption(request, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, nullptr, 0))
            return false;
        std::wstring header =
            L"X-XER-Token: " + std::wstring(token.begin(), token.end()) + L"\r\n";
        if (!WinHttpSendRequest(request, header.c_str(), static_cast<DWORD>(header.size()),
                                nullptr, 0, 0, 0) ||
            !WinHttpReceiveResponse(request, nullptr))
            return false;
        DWORD code = 0, size = sizeof(code);
        if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                 nullptr, &code, &size, nullptr) ||
            code != 101)
            return false;
        socket.handle = WinHttpWebSocketCompleteUpgrade(request, 0);
        if (!socket) return false;
        return true;
    }

    bool Exchange(std::string& data, std::string& reply) {
        reply.clear();
        if (WinHttpWebSocketSend(socket, WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE,
                                 data.data(), static_cast<DWORD>(data.size())))
            return false;

        WINHTTP_WEB_SOCKET_BUFFER_TYPE type{};
        do {
            char buffer[8192];
            DWORD count = 0;
            if (WinHttpWebSocketReceive(socket, buffer, sizeof(buffer), &count, &type) ||
                (type != WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE &&
                 type != WINHTTP_WEB_SOCKET_UTF8_FRAGMENT_BUFFER_TYPE))
                return false;
            reply.append(buffer, count);
            if (reply.size() > 4 * 1024 * 1024) return false;
        } while (type == WINHTTP_WEB_SOCKET_UTF8_FRAGMENT_BUFFER_TYPE);
        return true;
    }
};
}  // namespace XER::Surround
