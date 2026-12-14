#include "media/router/net_discovery.h"

#include <chrono>
#include <cstring>

#include "media/router/mdns.h"
#include "media/router/ssdp.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace XER::Media {

namespace {

#ifdef _WIN32
using socket_t = SOCKET;
constexpr socket_t kInvalid = INVALID_SOCKET;
void CloseSocket(socket_t s) { closesocket(s); }

struct WsaInit {
    WsaInit() { WSADATA d; WSAStartup(MAKEWORD(2, 2), &d); }
    ~WsaInit() { WSACleanup(); }
};
#else
using socket_t = int;
constexpr socket_t kInvalid = -1;
void CloseSocket(socket_t s) { close(s); }
struct WsaInit {};
#endif

// Sends one datagram to a multicast group, then collects everything
// that arrives within |window_ms|. One socket per round keeps state
// trivial; responses may be unicast back to our ephemeral port.
std::vector<std::vector<std::uint8_t>> MulticastRound(
    const std::vector<std::uint8_t>& query, const char* group,
    std::uint16_t port, int window_ms) {
    std::vector<std::vector<std::uint8_t>> responses;
    WsaInit wsa;

    socket_t fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd == kInvalid) return responses;

    // Allow immediate rebinding of the ephemeral port.
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR,
               reinterpret_cast<const char*>(&one), sizeof(one));

    // Multicast TTL 2: same-site discovery (UPnP DA recommends >=2).
    int ttl = 2;
    setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL,
               reinterpret_cast<const char*>(&ttl), sizeof(ttl));

    // Bind any ephemeral port so responses can be unicast to us.
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    local.sin_port = htons(0);
    if (bind(fd, reinterpret_cast<sockaddr*>(&local), sizeof(local)) != 0) {
        CloseSocket(fd);
        return responses;
    }

    sockaddr_in dest{};
    dest.sin_family = AF_INET;
    dest.sin_port = htons(port);
    inet_pton(AF_INET, group, &dest.sin_addr);

    sendto(fd, reinterpret_cast<const char*>(query.data()),
           static_cast<int>(query.size()), 0,
           reinterpret_cast<sockaddr*>(&dest), sizeof(dest));

    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(window_ms);
    while (std::chrono::steady_clock::now() < deadline) {
        const auto remaining =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                deadline - std::chrono::steady_clock::now())
                .count();
        if (remaining <= 0) break;
        fd_set readfds;
        FD_ZERO(&readfds);
        FD_SET(fd, &readfds);
        timeval tv{};
        tv.tv_sec = static_cast<long>(remaining / 1000);
        tv.tv_usec = static_cast<long>((remaining % 1000) * 1000);
        const int ready =
            select(static_cast<int>(fd) + 1, &readfds, nullptr, nullptr, &tv);
        if (ready <= 0) break;
        std::uint8_t buf[2048];
        const int n = recvfrom(fd, reinterpret_cast<char*>(buf), sizeof(buf),
                               0, nullptr, nullptr);
        if (n > 0) responses.emplace_back(buf, buf + n);
    }
    CloseSocket(fd);
    return responses;
}

}  // namespace

std::vector<std::string> RunSsdpDiscovery(const std::string& search_target,
                                          int mx_seconds) {
    const std::string request = BuildMSearch(search_target, mx_seconds);
    const auto raw = MulticastRound(
        std::vector<std::uint8_t>(request.begin(), request.end()),
        kSsdpMulticastAddress, kSsdpPort, mx_seconds * 1000);
    std::vector<std::string> out;
    out.reserve(raw.size());
    for (const auto& datagram : raw)
        out.emplace_back(datagram.begin(), datagram.end());
    return out;
}

std::vector<std::vector<std::uint8_t>> RunMdnsDiscovery(
    const std::string& service_type, int window_ms) {
    const auto query = BuildMdnsPtrQuery(service_type);
    return MulticastRound(query, kMdnsMulticastAddress, kMdnsPort,
                          window_ms);
}

}  // namespace XER::Media
