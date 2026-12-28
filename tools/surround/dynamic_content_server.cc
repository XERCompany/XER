// Local XER control bus. Audio and file contents stay in VideoEditor.
#include <winsock2.h>
#include <windows.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <openssl/sha.h>
#include "content/network/websocket/websocket_frame.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <thread>
#include <vector>

namespace {
using namespace XER::Network::WebSocket;
using Clock = std::chrono::steady_clock;
constexpr size_t kMessageLimit = 4 * 1024 * 1024;

// The editor owns the timeline. Retain one snapshot and at most one edit
// awaiting pickup, so a slow peer cannot build up an unbounded queue.
struct Bus {
    std::mutex lock;
    bool editor = false, studio = false;
    std::string token, scene, pending;
    Clock::time_point last;
    std::atomic<int> clients{0};

    std::string exchange(bool video, std::string data) {
        std::lock_guard guard(lock);
        if (video) {
            last = Clock::now();
            scene = std::move(data);
            std::string result;
            result.swap(pending);
            return result.empty() ? "{}" : result;
        }
        if (!editor || scene.empty() || Clock::now() - last > std::chrono::seconds(3)) {
            pending.clear();
            return R"({"type":"offline"})";
        }
        if (data != "{}") {
            if (!pending.empty()) return R"({"type":"busy"})";
            pending = std::move(data);
        }
        return scene;
    }
};

bool sendAll(SOCKET s, const char* p, size_t n) {
    while (n) {
        int sent = send(s, p, static_cast<int>(n), 0);
        if (sent <= 0) return false;
        p += sent;
        n -= sent;
    }
    return true;
}

bool frame(SOCKET s, WebSocketOpcode op, const std::string& text) {
    WebSocketFrame f;
    f.opcode = op;
    f.payload.assign(text.begin(), text.end());
    auto bytes = EncodeFrame(f);
    return sendAll(s, reinterpret_cast<const char*>(bytes.data()), bytes.size());
}

bool receive(SOCKET s, uint8_t* buf, size_t count) {
    while (count) {
        int n = recv(s, reinterpret_cast<char*>(buf), static_cast<int>(count), 0);
        if (n <= 0) return false;
        count -= n;
        buf += n;
    }
    return true;
}

bool readFrame(SOCKET s, WebSocketFrame& out) {
    uint8_t h[10];
    if (!receive(s, h, 2) || !(h[1] & 128) || (h[0] & 112)) return false;
    size_t len = h[1] & 127, ext = len == 126 ? 2 : len == 127 ? 8 : 0;
    if (ext) {
        if (!receive(s, h + 2, ext)) return false;
        len = 0;
        for (size_t i = 0; i < ext; i++) {
            len = len * 256 + h[2 + i];
            if (len > kMessageLimit) return false;
        }
        if (len < (ext == 2 ? 126u : 65536u)) return false;
    }
    if ((h[0] & 8) && (!(h[0] & 128) || len > 125)) return false;
    std::vector<uint8_t> bytes(2 + ext + 4 + len);
    std::copy_n(h, 2 + ext, bytes.begin());
    return receive(s, bytes.data() + 2 + ext, 4 + len) &&
           DecodeFrame(bytes.data(), bytes.size(), &out) == bytes.size();
}

std::string lower(std::string v) {
    for (auto& ch : v)
        if (ch >= 'A' && ch <= 'Z') ch += 32;
    return v;
}

struct Peer {
    SOCKET s;
    std::shared_ptr<Bus> bus;
    bool video = false, owned = false;

    ~Peer() {
        closesocket(s);
        std::lock_guard guard(bus->lock);
        if (owned) {
            (video ? bus->editor : bus->studio) = false;
            if (video) bus->scene.clear();
            bus->pending.clear();
        }
        --bus->clients;
    }

    bool upgrade() {
        std::string request;
        char ch;
        auto deadline = Clock::now() + std::chrono::seconds(5);
        while (request.size() < 8192 && Clock::now() < deadline) {
            if (recv(s, &ch, 1, 0) != 1) return false;
            request += ch;
            if (request.ends_with("\r\n\r\n")) break;
        }
        if (!request.ends_with("\r\n\r\n")) return false;
        std::istringstream in(request);
        std::string line;
        std::getline(in, line);
        video = line == "GET /xer/video HTTP/1.1\r";
        if (!video && line != "GET /xer/studio HTTP/1.1\r") return false;
        std::map<std::string, std::string> headers;
        while (std::getline(in, line) && line != "\r") {
            auto sep = line.find(':');
            if (sep == std::string::npos) return false;
            auto value = line.substr(sep + 1);
            value.erase(0, value.find_first_not_of(" \t"));
            value.erase(value.find_last_not_of(" \t\r") + 1);
            if (!headers.emplace(lower(line.substr(0, sep)), value).second) return false;
        }
        auto key = headers["sec-websocket-key"];
        if (headers.contains("origin") || headers["x-xer-token"] != bus->token ||
            headers["sec-websocket-version"] != "13" || key.size() != 24 ||
            lower(headers["upgrade"]) != "websocket" ||
            lower(headers["connection"]).find("upgrade") == std::string::npos)
            return false;
        {
            std::lock_guard guard(bus->lock);
            auto& slot = video ? bus->editor : bus->studio;
            if (slot) return false;
            slot = owned = true;
        }
        key += "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
        unsigned char hash[SHA_DIGEST_LENGTH], encoded[32];
        if (!SHA1(reinterpret_cast<const unsigned char*>(key.data()), key.size(), hash))
            return false;
        EVP_EncodeBlock(encoded, hash, sizeof(hash));
        std::string response =
            "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: "
            "Upgrade\r\nSec-WebSocket-Accept: ";
        response += reinterpret_cast<const char*>(encoded);
        response += "\r\n\r\n";
        return sendAll(s, response.data(), response.size());
    }

    void run() {
        DWORD ms = 8000;
        for (int opt : {SO_RCVTIMEO, SO_SNDTIMEO})
            setsockopt(s, SOL_SOCKET, opt, reinterpret_cast<const char*>(&ms), sizeof(ms));
        if (!upgrade()) {
            constexpr char no[] =
                "HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            sendAll(s, no, sizeof(no) - 1);
            return;
        }
        bool fragment = false;
        std::string message;
        WebSocketFrame f;
        while (readFrame(s, f)) {
            using Op = WebSocketOpcode;
            std::string data(f.payload.begin(), f.payload.end());
            if (f.opcode == Op::kClose) {
                frame(s, Op::kClose, data);
                return;
            }
            if (f.opcode == Op::kPing) {
                if (!frame(s, Op::kPong, data)) return;
                continue;
            }
            if (f.opcode == Op::kPong) continue;
            if (f.opcode != (fragment ? Op::kContinuation : Op::kText) ||
                message.size() + data.size() > kMessageLimit)
                return;
            message += data;
            fragment = !f.fin;
            if (fragment) continue;
            if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, message.data(),
                                     static_cast<int>(message.size()), nullptr, 0))
                return;
            if (!frame(s, Op::kText, bus->exchange(video, std::move(message)))) return;
            message.clear();
        }
    }
};
}  // namespace

int main(int argc, char** argv) {
    const bool automatic = argc > 1 && std::string(argv[1]) == "--auto";
    // The offline integration test runs in an isolated temporary profile.
    const bool testing = GetEnvironmentVariableW(L"XER_SURROUND_TEST", nullptr, 0) != 0;
    const wchar_t* name =
        testing ? L"Local\\XER.DynamicContent.test" : L"Local\\XER.DynamicContent.v1";
    HANDLE singleton = CreateMutexW(nullptr, FALSE, name);
    if (!singleton) return 1;
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;
    WSADATA wd{};
    if (WSAStartup(MAKEWORD(2, 2), &wd) != 0) return 1;
    SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int len = sizeof(address);
    if (bind(listener, reinterpret_cast<sockaddr*>(&address), len) ||
        getsockname(listener, reinterpret_cast<sockaddr*>(&address), &len) ||
        listen(listener, 8))
        return 2;
    auto bus = std::make_shared<Bus>();
    unsigned char bytes[32];
    if (RAND_bytes(bytes, 32) != 1) return 3;
    for (auto b : bytes) {
        const char* hex = "0123456789abcdef";
        bus->token += hex[b >> 4];
        bus->token += hex[b & 15];
    }
    wchar_t local[32768];
    DWORD size = GetEnvironmentVariableW(L"LOCALAPPDATA", local, 32768);
    if (!size || size >= 32768) return 4;
    auto dir = std::filesystem::path(local) / "XER";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    auto file = dir / "DynamicContent.endpoint", tmp = dir / "DynamicContent.endpoint.tmp";
    std::ofstream desc(tmp, std::ios::binary);
    desc << ntohs(address.sin_port) << "\n" << bus->token;
    desc.close();
    if (!desc || !MoveFileExW(tmp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING)) return 5;
    std::cout << "DynamicContentServer ws://127.0.0.1:" << ntohs(address.sin_port) << "/xer/"
              << std::endl;
    auto idle = Clock::now();
    for (;;) {
        fd_set sockets;
        FD_ZERO(&sockets);
        FD_SET(listener, &sockets);
        timeval tv{1, 0};
        int ready = select(0, &sockets, nullptr, nullptr, &tv);
        if (ready < 0) break;
        if (ready) {
            SOCKET s = accept(listener, nullptr, nullptr);
            if (s == INVALID_SOCKET) continue;
            if (bus->clients >= 6) {
                closesocket(s);
                continue;
            }
            ++bus->clients;
            std::thread([s, bus] {
                Peer peer{s, bus};
                peer.run();
            }).detach();
        }
        if (bus->clients) idle = Clock::now();
        if (automatic && Clock::now() - idle > std::chrono::seconds(30)) break;
    }
    std::filesystem::remove(file, ec);
    closesocket(listener);
    WSACleanup();
    CloseHandle(singleton);
    return 0;
}
