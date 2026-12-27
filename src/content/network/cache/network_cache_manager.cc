/**
 * This file is part of XER, Network open source project.
 * Copyright (C) 2026 Yoshi A.
 */
#include "content/network/cache/network_cache_manager.h"

#include <absl/strings/str_cat.h>
#include <absl/strings/str_join.h>
#include <absl/strings/str_split.h>
#include <string_view>

namespace XER::Network::Cache {

NetworkCacheManager::NetworkCacheManager()
    : cache_manager_(XER::Cache::CacheManager::Instance()) {
}

NetworkCacheManager& NetworkCacheManager::Instance() {
    static NetworkCacheManager instance;
    return instance;
}

std::string NetworkCacheManager::HttpCacheKey(const std::string& url) const {
    return absl::StrCat("http_response/", url);
}

std::string NetworkCacheManager::DnsCacheKey(const std::string& hostname) const {
    return absl::StrCat("dns/", hostname);
}

std::string NetworkCacheManager::SslCacheKey(const std::string& host) const {
    return absl::StrCat("ssl_session/", host);
}

template<typename EntryType>
bool NetworkCacheManager::IsEntryExpired(const EntryType& entry) const {
    auto now = std::chrono::system_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(now - entry.cached_at);
    return elapsed >= entry.ttl;
}

bool NetworkCacheManager::CacheHttpResponse(const std::string& url,
                                           const HttpResponseCacheEntry& response,
                                           std::string* error) {
    std::vector<uint8_t> serialized;
    if (!SerializeHttpResponse(response, &serialized, error)) {
        return false;
    }

    const auto ttl = response.ttl.count() ? response.ttl : default_http_ttl_;
    const auto age = response.cached_at == std::chrono::system_clock::time_point{}
        ? std::chrono::seconds::zero()
        : std::chrono::duration_cast<std::chrono::seconds>(
              std::chrono::system_clock::now() - response.cached_at);
    if (age >= ttl) {
        InvalidateHttpResponse(url);
        return true;
    }
    return cache_manager_.Persistent().WriteBinary(
        XER::Cache::MakeEntryWithTtl("network", HttpCacheKey(url), "response",
                                     static_cast<uint32_t>((ttl - age).count())),
        serialized, error);
}

std::optional<HttpResponseCacheEntry> NetworkCacheManager::GetCachedHttpResponse(
    const std::string& url,
    std::string* error) {

    std::vector<uint8_t> data;
    if (!cache_manager_.ReadPersistentBinary(
            "network",
            HttpCacheKey(url),
            "response",
            &data,
            error)) {
        return std::nullopt;
    }

    HttpResponseCacheEntry entry;
    if (!DeserializeHttpResponse(data, &entry, error)) {
        InvalidateHttpResponse(url);
        return std::nullopt;
    }

    // Check if expired
    if (IsEntryExpired(entry)) {
        InvalidateHttpResponse(url);
        return std::nullopt;
    }

    return entry;
}

void NetworkCacheManager::InvalidateHttpResponse(const std::string& url) {
    cache_manager_.Persistent().Remove(cache_manager_.EntryFor("network", HttpCacheKey(url), "response"), nullptr);
}

void NetworkCacheManager::ClearHttpResponses() {
    cache_manager_.Persistent().ClearNamed("network", "response");
}

bool NetworkCacheManager::CacheDnsEntry(const std::string& hostname,
                                       const DnsCacheEntry& entry,
                                       std::string* error) {
    // Serialize DNS entry
    std::string serialized = absl::StrJoin(entry.ip_addresses, ",");

    const auto ttl = (entry.ttl.count() ? entry.ttl : default_dns_ttl_).count();
    if (ttl <= 0 || ttl > UINT32_MAX) {
        if (error) *error = "Invalid network cache lifetime";
        return false;
    }
    return cache_manager_.Persistent().WriteText(
        XER::Cache::MakeEntryWithTtl("network", DnsCacheKey(hostname), "ips",
                                     static_cast<uint32_t>(ttl)), serialized, error);
}

std::optional<DnsCacheEntry> NetworkCacheManager::GetCachedDnsEntry(
    const std::string& hostname,
    std::string* error) {

    std::string serialized;
    if (!cache_manager_.ReadPersistentText(
            "network",
            DnsCacheKey(hostname),
            "ips",
            &serialized,
            error)) {
        return std::nullopt;
    }

    // Deserialize IP addresses
    DnsCacheEntry entry;
    std::vector<absl::string_view> parts = absl::StrSplit(serialized, ',');
    for (const auto& part : parts) {
        entry.ip_addresses.push_back(std::string(part));
    }
    entry.cached_at = std::chrono::system_clock::now();
    entry.ttl = default_dns_ttl_;

    // Check if expired
    if (IsEntryExpired(entry)) {
        InvalidateDnsEntry(hostname);
        return std::nullopt;
    }

    return entry;
}

void NetworkCacheManager::InvalidateDnsEntry(const std::string& hostname) {
    cache_manager_.Persistent().Remove(cache_manager_.EntryFor("network", DnsCacheKey(hostname), "ips"), nullptr);
}

void NetworkCacheManager::ClearDnsCache() {
    cache_manager_.Persistent().ClearNamed("network", "ips");
}

bool NetworkCacheManager::CacheSslSession(const std::string& host,
                                         const SslSessionCacheEntry& entry,
                                         std::string* error) {
    std::vector<uint8_t> data(entry.session_data.begin(), entry.session_data.end());

    const auto ttl = (entry.ttl.count() ? entry.ttl : default_ssl_ttl_).count();
    if (ttl <= 0 || ttl > UINT32_MAX) {
        if (error) *error = "Invalid network cache lifetime";
        return false;
    }
    return cache_manager_.Persistent().WriteBinary(
        XER::Cache::MakeEntryWithTtl("network", SslCacheKey(host), "session",
                                     static_cast<uint32_t>(ttl)), data, error);
}

std::optional<SslSessionCacheEntry> NetworkCacheManager::GetCachedSslSession(
    const std::string& host,
    std::string* error) {

    std::vector<uint8_t> data;
    if (!cache_manager_.ReadPersistentBinary(
            "network",
            SslCacheKey(host),
            "session",
            &data,
            error)) {
        return std::nullopt;
    }

    SslSessionCacheEntry entry;
    entry.session_data = std::string(data.begin(), data.end());
    entry.cached_at = std::chrono::system_clock::now();
    entry.ttl = default_ssl_ttl_;

    // Check if expired
    if (IsEntryExpired(entry)) {
        InvalidateSslSession(host);
        return std::nullopt;
    }

    return entry;
}

void NetworkCacheManager::InvalidateSslSession(const std::string& host) {
    cache_manager_.Persistent().Remove(cache_manager_.EntryFor("network", SslCacheKey(host), "session"), nullptr);
}

void NetworkCacheManager::ClearSslSessions() {
    cache_manager_.Persistent().ClearNamed("network", "session");
}

std::optional<NetworkCacheManager::Counts> NetworkCacheManager::TryGetCounts() const {
    const auto& store = cache_manager_.Persistent();
    const auto http = store.TryCountNamed("network", "response");
    const auto dns = store.TryCountNamed("network", "ips");
    const auto ssl = store.TryCountNamed("network", "session");
    if (!http || !dns || !ssl) return std::nullopt;
    return Counts{*http, *dns, *ssl};
}

size_t NetworkCacheManager::GetHttpResponseCount() const {
    return cache_manager_.Persistent().CountNamed("network", "response");
}

size_t NetworkCacheManager::GetDnsEntryCount() const {
    return cache_manager_.Persistent().CountNamed("network", "ips");
}

size_t NetworkCacheManager::GetSslSessionCount() const {
    return cache_manager_.Persistent().CountNamed("network", "session");
}

bool NetworkCacheManager::SerializeHttpResponse(const HttpResponseCacheEntry& entry,
                                               std::vector<uint8_t>* out,
                                               std::string* error) {
    // XHR1: little-endian u32 status, timestamp (two words), TTL,
    // header count and length-prefixed names/values, followed by raw body.
    const auto& headers = entry.headers.All();
    const auto ttl = entry.ttl.count() ? entry.ttl : default_http_ttl_;
    const auto stamp = entry.cached_at == std::chrono::system_clock::time_point{}
        ? std::chrono::system_clock::now() : entry.cached_at;
    const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(
        stamp.time_since_epoch()).count();
    if (stamp > std::chrono::system_clock::now() || seconds < 0 || ttl.count() < 0 || ttl.count() > UINT32_MAX ||
        entry.status_code < 100 || entry.status_code > 599 || headers.size() > UINT32_MAX) {
        if (error) *error = "Invalid HTTP cache metadata";
        return false;
    }
    out->assign({'X', 'H', 'R', '1'});
    auto put = [&](uint32_t v) {
        for (unsigned shift = 0; shift < 32; shift += 8)
            out->push_back(static_cast<uint8_t>(v >> shift));
    };
    put(static_cast<uint32_t>(entry.status_code));
    put(static_cast<uint32_t>(seconds));
    put(static_cast<uint32_t>(seconds >> 32));
    put(static_cast<uint32_t>(ttl.count()));
    put(static_cast<uint32_t>(headers.size()));
    for (const auto& [name, value] : headers) {
        for (const auto* field : {&name, &value}) {
            if (field->size() > UINT32_MAX) {
                if (error) *error = "HTTP cache header too long";
                return false;
            }
            put(static_cast<uint32_t>(field->size()));
            out->insert(out->end(), field->begin(), field->end());
        }
    }
    out->insert(out->end(), entry.body.begin(), entry.body.end());
    return true;
}

bool NetworkCacheManager::DeserializeHttpResponse(const std::vector<uint8_t>& data,
                                                  HttpResponseCacheEntry* out,
                                                  std::string* error) {
    auto invalid = [&] {
        if (error) *error = "Invalid or legacy HTTP cache record";
        return false;
    };
    // Legacy entries contain no headers or reliable timestamp. Re-fetch them.
    if (data.size() < 24 || std::string_view(reinterpret_cast<const char*>(data.data()), 4)
            != "XHR1") return invalid();
    size_t pos = 4;
    auto get = [&] {
        uint32_t value = 0;
        for (unsigned shift = 0; shift < 32; shift += 8)
            value |= static_cast<uint32_t>(data[pos++]) << shift;
        return value;
    };
    const auto status = get();
    const uint64_t low = get();
    const uint64_t seconds = low | (static_cast<uint64_t>(get()) << 32);
    const auto ttl = get();
    const auto count = get();
    using namespace std::chrono;
    const auto now = duration_cast<std::chrono::seconds>(system_clock::now().time_since_epoch());
    if (status < 100 || status > 599 || seconds > static_cast<uint64_t>(now.count()) ||
        count > (data.size() - pos) / 8) return invalid();
    out->status_code = static_cast<int>(status);
    out->cached_at = time_point_cast<system_clock::duration>(
        sys_seconds{std::chrono::seconds{static_cast<int64_t>(seconds)}});
    out->ttl = std::chrono::seconds(ttl);
    auto field = [&](std::string& text) {
        if (data.size() - pos < 4) return false;
        const auto size = get();
        if (size > data.size() - pos) return false;
        text.assign(reinterpret_cast<const char*>(data.data() + pos), size);
        pos += size;
        return true;
    };
    for (uint32_t i = 0; i < count; ++i) {
        std::string name, value;
        if (!field(name) || !field(value) || name.empty()) return invalid();
        out->headers.Set(name, value);
    }
    out->body.assign(data.begin() + pos, data.end());
    return true;
}

} // namespace XER::Network::Cache
