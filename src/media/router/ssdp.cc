#include "media/router/ssdp.h"

#include <algorithm>
#include <sstream>

namespace XER::Media {

std::string BuildMSearch(const std::string& search_target, int mx_seconds) {
    // UPnP DA 1.1 section 1.3.2 — exact header set and casing.
    std::ostringstream out;
    out << "M-SEARCH * HTTP/1.1\r\n"
        << "HOST: " << kSsdpMulticastAddress << ':' << kSsdpPort << "\r\n"
        << "MAN: \"ssdp:discover\"\r\n"
        << "MX: " << mx_seconds << "\r\n"
        << "ST: " << search_target << "\r\n"
        << "\r\n";
    return out.str();
}

bool ParseSsdpDatagram(const std::string& datagram, SsdpMessage* out) {
    if (!out) return false;
    std::istringstream in(datagram);
    std::string line;
    if (!std::getline(in, line)) return false;
    if (!line.empty() && line.back() == '\r') line.pop_back();

    if (line == "M-SEARCH * HTTP/1.1") {
        out->type = SsdpMessage::Type::kMSearch;
    } else if (line == "NOTIFY * HTTP/1.1") {
        out->type = SsdpMessage::Type::kNotify;
    } else if (line == "HTTP/1.1 200 OK") {
        out->type = SsdpMessage::Type::kResponse;
    } else {
        return false;
    }

    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) break;  // end of headers
        const auto colon = line.find(':');
        if (colon == std::string::npos) return false;
        std::string key = line.substr(0, colon);
        std::transform(key.begin(), key.end(), key.begin(),
                       [](unsigned char c) { return std::tolower(c); });
        std::string value = line.substr(colon + 1);
        // Trim leading whitespace (RFC 2616 OWS).
        const auto first = value.find_first_not_of(" \t");
        if (first != std::string::npos) value.erase(0, first);
        out->headers[key] = value;
    }
    return true;
}

}  // namespace XER::Media
