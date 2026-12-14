#include "media/router/mdns.h"

namespace XER::Media {

namespace {

void AppendU16(std::uint16_t v, std::vector<std::uint8_t>* out) {
    out->push_back(static_cast<std::uint8_t>(v >> 8));
    out->push_back(static_cast<std::uint8_t>(v));
}

std::uint16_t ReadU16(const std::vector<std::uint8_t>& p, std::size_t at) {
    return static_cast<std::uint16_t>((p[at] << 8) | p[at + 1]);
}

std::uint32_t ReadU32(const std::vector<std::uint8_t>& p, std::size_t at) {
    return (static_cast<std::uint32_t>(p[at]) << 24) |
           (static_cast<std::uint32_t>(p[at + 1]) << 16) |
           (static_cast<std::uint32_t>(p[at + 2]) << 8) |
           static_cast<std::uint32_t>(p[at + 3]);
}

}  // namespace

std::vector<std::uint8_t> EncodeDnsName(const std::string& dotted) {
    std::vector<std::uint8_t> out;
    std::size_t start = 0;
    while (start <= dotted.size()) {
        const auto dot = dotted.find('.', start);
        const std::string label = dotted.substr(
            start, dot == std::string::npos ? std::string::npos
                                            : dot - start);
        if (label.empty() && dot == std::string::npos) break;
        out.push_back(static_cast<std::uint8_t>(label.size()));
        out.insert(out.end(), label.begin(), label.end());
        if (dot == std::string::npos) break;
        start = dot + 1;
    }
    out.push_back(0);  // root terminator
    return out;
}

bool DecodeDnsName(const std::vector<std::uint8_t>& packet,
                   std::size_t offset, std::string* out,
                   std::size_t* next_offset) {
    std::string name;
    std::size_t pos = offset;
    bool jumped = false;
    std::size_t end_pos = 0;
    int hops = 0;
    while (true) {
        if (pos >= packet.size() || ++hops > 32) return false;
        const std::uint8_t len = packet[pos];
        if ((len & 0xc0) == 0xc0) {
            // Compression pointer (RFC 1035 4.1.4).
            if (pos + 1 >= packet.size()) return false;
            const std::uint16_t ptr =
                static_cast<std::uint16_t>(((len & 0x3f) << 8) |
                                           packet[pos + 1]);
            if (!jumped) end_pos = pos + 2;
            jumped = true;
            pos = ptr;
            continue;
        }
        if (len == 0) {
            if (!jumped) end_pos = pos + 1;
            break;
        }
        pos += 1;
        if (pos + len > packet.size()) return false;
        if (!name.empty()) name += '.';
        name.append(reinterpret_cast<const char*>(packet.data() + pos),
                    len);
        pos += len;
    }
    if (out) *out = name;
    if (next_offset) *next_offset = end_pos;
    return true;
}

std::vector<std::uint8_t> BuildMdnsPtrQuery(const std::string& service_type) {
    std::vector<std::uint8_t> out;
    // Header (RFC 6762 18: query id 0, no flags, 1 question).
    AppendU16(0, &out);      // id
    AppendU16(0, &out);      // flags
    AppendU16(1, &out);      // qdcount
    AppendU16(0, &out);      // ancount
    AppendU16(0, &out);      // nscount
    AppendU16(0, &out);      // arcount
    auto name = EncodeDnsName(service_type);
    out.insert(out.end(), name.begin(), name.end());
    AppendU16(12, &out);     // QTYPE PTR
    AppendU16(1, &out);      // QCLASS IN (QU bit clear: multicast question)
    return out;
}

namespace {

bool ParseTxt(const std::vector<std::uint8_t>& packet, std::size_t at,
              std::size_t len, std::map<std::string, std::string>* txt) {
    std::size_t pos = at;
    const std::size_t end = at + len;
    while (pos < end) {
        const std::uint8_t slen = packet[pos++];
        if (pos + slen > end) return false;
        const std::string entry(
            reinterpret_cast<const char*>(packet.data() + pos), slen);
        pos += slen;
        const auto eq = entry.find('=');
        if (eq == std::string::npos)
            (*txt)[entry] = {};
        else
            (*txt)[entry.substr(0, eq)] = entry.substr(eq + 1);
    }
    return true;
}

}  // namespace

bool ParseMdnsResponse(const std::vector<std::uint8_t>& packet,
                       std::vector<MdnsService>* services) {
    if (!services || packet.size() < 12) return false;
    const std::uint16_t qd = ReadU16(packet, 4);
    const std::uint16_t an = ReadU16(packet, 6);
    const std::uint16_t ns = ReadU16(packet, 8);
    const std::uint16_t ar = ReadU16(packet, 10);

    std::size_t pos = 12;
    // Skip questions.
    for (int i = 0; i < qd; ++i) {
        if (!DecodeDnsName(packet, pos, nullptr, &pos)) return false;
        if (pos + 4 > packet.size()) return false;
        pos += 4;  // qtype + qclass
    }

    // Answers + authority + additional are one record stream for
    // discovery purposes.
    const std::uint32_t total =
        static_cast<std::uint32_t>(an) + ns + ar;
    // Keyed by PTR instance name so records chain together.
    std::map<std::string, MdnsService> by_instance;
    std::map<std::string, std::string> ptr_target;   // service type -> instance
    std::map<std::string, MdnsService*> srv_owner;

    for (std::uint32_t i = 0; i < total; ++i) {
        std::string name;
        if (!DecodeDnsName(packet, pos, &name, &pos)) return false;
        if (pos + 10 > packet.size()) return false;
        const std::uint16_t type = ReadU16(packet, pos);
        // class at pos+2 unused (cache-flush bit in high bit)
        pos += 8;  // type(2) class(2) ttl(4)
        const std::uint16_t rdlen = ReadU16(packet, pos);
        pos += 2;
        if (pos + rdlen > packet.size()) return false;

        switch (type) {
            case 12: {  // PTR
                std::string target;
                std::size_t dummy;
                if (!DecodeDnsName(packet, pos, &target, &dummy))
                    return false;
                by_instance[target].instance = target;
                break;
            }
            case 33: {  // SRV: priority weight port target
                if (rdlen < 7) return false;
                const std::uint16_t port = ReadU16(packet, pos + 4);
                std::string host;
                std::size_t dummy;
                if (!DecodeDnsName(packet, pos + 6, &host, &dummy))
                    return false;
                // The SRV record name IS the instance name.
                auto& svc = by_instance[name];
                svc.instance = name;
                svc.port = port;
                svc.host = host;
                break;
            }
            case 16: {  // TXT
                auto& svc = by_instance[name];
                svc.instance = name;
                if (!ParseTxt(packet, pos, rdlen, &svc.txt)) return false;
                break;
            }
            case 1: {  // A record: host name -> address
                if (rdlen != 4) return false;
                char addr[16];
                std::snprintf(addr, sizeof(addr), "%u.%u.%u.%u",
                              packet[pos], packet[pos + 1], packet[pos + 2],
                              packet[pos + 3]);
                // Attach to every service whose SRV target is this host;
                // also remember for services parsed later.
                bool attached = false;
                for (auto& [inst, svc] : by_instance) {
                    if (svc.host == name) {
                        svc.address = addr;
                        attached = true;
                    }
                }
                if (!attached) {
                    // Host-first ordering: stash on a synthetic entry
                    // keyed by host; merged below.
                    by_instance["@host:" + name].address = addr;
                    by_instance["@host:" + name].host = name;
                }
                break;
            }
            default:
                break;
        }
        pos += rdlen;
    }

    // Merge host-first A records into their services.
    std::vector<std::string> drop;
    for (auto& [key, svc] : by_instance) {
        if (key.rfind("@host:", 0) != 0) continue;
        for (auto& [inst, target] : by_instance) {
            if (inst != key && target.host == svc.host &&
                target.address.empty())
                target.address = svc.address;
        }
        drop.push_back(key);
    }
    for (const auto& key : drop) by_instance.erase(key);

    services->clear();
    for (auto& [key, svc] : by_instance)
        if (!svc.instance.empty()) services->push_back(std::move(svc));
    return true;
}

}  // namespace XER::Media
