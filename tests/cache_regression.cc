#include "audio/audio_core/audio_cache_manager.h"
#include "content/network/cache/network_cache_manager.h"

#include "cache/cache_utils.h"
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <fstream>

#define CHECK(expr) do { if (!(expr)) { \
    std::cerr << __LINE__ << ": " #expr " failed\n"; return 1; } } while (false)

int main() {
    namespace fs = std::filesystem;
    using namespace std::chrono;
    using namespace XER::Audio::Core;
    using namespace XER::Network::Cache;
    const auto dir = fs::temp_directory_path() /
        ("xer-cache-test-" + std::to_string(steady_clock::now().time_since_epoch().count()));
    CHECK(fs::create_directory(dir));
#ifdef _WIN32
    CHECK(_putenv_s("ENGINE_CACHE_DIR", dir.string().c_str()) == 0);
#else
    CHECK(setenv("ENGINE_CACHE_DIR", dir.string().c_str(), 1) == 0);
#endif
    auto& store = XER::Cache::CacheManager::Instance();
    CHECK(fs::equivalent(store.RootDirectory(), dir));
    auto& audio = AudioCacheManager::Instance();
    auto& network = NetworkCacheManager::Instance();
    CHECK(network.TryGetCounts() && network.TryGetCounts()->http == 0);
    XER::Cache::PersistentStorage inaccessible(dir / "file");
    std::ofstream(dir / "file") << "not a directory";
    CHECK(!inaccessible.TryCountNamed("network", "response"));
    const auto target = dir / "previous.mp4";
    std::ofstream(target) << "good";
    CHECK(!XER::Cache::CommitTempFile(dir / "missing.partial", target, nullptr));
    CHECK(fs::file_size(target) == 4);
    AudioFileMetadata metadata{44100, 2, 16, 44100, 1.0, "wav"};
    EffectPreset preset{};
    preset.parameters = {1, 2};
    AnalysisResultCache analysis{};
    analysis.result_data = {3, 4};
    std::string error;
    for (int write = 0; write < 2; ++write) {
        CHECK(audio.CacheAudioMetadata("single", metadata, &error));
        CHECK(audio.CacheEffectPreset("single", preset, &error));
        CHECK(audio.CacheAnalysisResult("peak", "single", analysis, &error));
        CHECK(audio.GetMetadataCount() == 1);
        CHECK(audio.GetPresetCount() == 1);
        CHECK(audio.GetAnalysisCount() == 1);
    }
    audio.InvalidateMetadata("single");
    audio.InvalidatePreset("single");
    audio.InvalidateAnalysisResult("peak", "single");
    CHECK(audio.GetMetadataCount() == 0);
    CHECK(audio.GetPresetCount() == 0);
    CHECK(audio.GetAnalysisCount() == 0);
    for (const auto* key : {"one", "two"}) {
        CHECK(audio.CacheAudioMetadata(key, metadata, &error));
        CHECK(audio.CacheEffectPreset(key, preset, &error));
        CHECK(audio.CacheAnalysisResult("peak", key, analysis, &error));
    }
    CHECK(audio.CacheEffectPreset("one", preset, &error));
    CHECK(audio.GetPresetCount() == 2 && audio.GetMetadataCount() == 2);
    audio.InvalidateMetadata("one");
    audio.InvalidatePreset("one");
    audio.InvalidateAnalysisResult("peak", "one");
    CHECK(!audio.GetCachedMetadata("one", &error));
    CHECK(!audio.GetCachedPreset("one", &error));
    CHECK(!audio.GetCachedAnalysisResult("peak", "one", &error));
    CHECK(audio.GetAnalysisCount() == 1 && audio.GetPresetCount() == 1);
    audio.ClearMetadataCache();
    CHECK(!audio.GetCachedMetadata("two", &error));
    CHECK(audio.GetCachedPreset("two", &error));
    CHECK(audio.GetCachedAnalysisResult("peak", "two", &error));

    HttpResponseCacheEntry http{};
    http.status_code = 206;
    http.headers.Set("Content-Type", "application/octet-stream");
    http.headers.Set("ETag", "\"a:b\"");
    http.body = {0, 255, 128, 0, 1};
    http.ttl = seconds(120);
    DnsCacheEntry dns{};
    dns.ip_addresses = {"127.0.0.1", "::1"};
    SslSessionCacheEntry session{};
    session.session_data = "fixture";
    for (const auto* key : {"a", "b"}) {
        CHECK(network.CacheHttpResponse(key, http, &error));
        CHECK(network.CacheDnsEntry(key, dns, &error));
        CHECK(network.CacheSslSession(key, session, &error));
    }
    const auto saved = network.GetCachedHttpResponse("a", &error);
    CHECK(saved && saved->body == http.body && saved->status_code == 206);
    CHECK(saved->headers.All() == http.headers.All() && saved->ttl == http.ttl);
    network.InvalidateHttpResponse("a");
    network.InvalidateDnsEntry("a");
    network.InvalidateSslSession("a");
    CHECK(!network.GetCachedHttpResponse("a", &error));
    CHECK(!network.GetCachedDnsEntry("a", &error));
    CHECK(!network.GetCachedSslSession("a", &error));
    CHECK(network.GetHttpResponseCount() == 1 && network.GetDnsEntryCount() == 1);
    network.ClearHttpResponses();
    CHECK(!network.GetCachedHttpResponse("b", &error));
    CHECK(network.GetCachedDnsEntry("b", &error));
    CHECK(network.GetCachedSslSession("b", &error));
    // Expire persisted entries without depending on wall-clock sleeps.
    const auto dns_path = store.PathFor("network", "dns/b", "ips");
    std::ofstream(dns_path.string() + ".ttl") << "1";
    CHECK(!network.GetCachedDnsEntry("b", &error));
    CHECK(!fs::exists(dns_path));
    CHECK(network.GetDnsEntryCount() == 0);
    CHECK(network.CacheDnsEntry("b", dns, &error));
    network.ClearDnsCache();
    network.ClearSslSessions();
    CHECK(network.GetDnsEntryCount() == 0 && network.GetSslSessionCount() == 0);
    CHECK(audio.GetPresetCount() == 1);
    const auto preset_path = store.PathFor("audio", "audio_preset:two", "preset");
    std::ofstream(preset_path.string() + ".ttl") << "1";
    CHECK(audio.GetPresetCount() == 0);
    CHECK(!audio.GetCachedPreset("two", &error));
    CHECK(audio.CacheEffectPreset("two", preset, &error));
    audio.ClearAnalysisCache();
    audio.ClearPresetCache();
    CHECK(audio.GetAnalysisCount() == 0 && audio.GetPresetCount() == 0);
    http.cached_at = system_clock::now() - seconds(130);
    CHECK(network.CacheHttpResponse("old", http, &error));
    CHECK(!network.GetCachedHttpResponse("old", &error));
    CHECK(store.WritePersistentBinary("network", "http_response/legacy", "response",
                                      {200, 0, 0, 0, 42}, &error));
    CHECK(!network.GetCachedHttpResponse("legacy", &error));
    CHECK(network.GetHttpResponseCount() == 0);
    http.cached_at = {};
    CHECK(network.CacheHttpResponse("corrupt", http, &error));
    std::vector<uint8_t> truncated;
    CHECK(store.ReadPersistentBinary("network", "http_response/corrupt", "response",
                                     &truncated, &error));
    truncated.resize(25);
    CHECK(store.WritePersistentBinary("network", "http_response/corrupt", "response",
                                      truncated, &error));
    CHECK(!network.GetCachedHttpResponse("corrupt", &error));
    fs::remove_all(dir);
    std::cout << "Cache regression checks passed\n";
}
