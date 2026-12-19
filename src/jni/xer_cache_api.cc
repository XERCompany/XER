#include "cache/cache_manager.h"
#include <absl/strings/escaping.h>
#include <cstdint>
#include <vector>

#include "xer_jni_common.h"

namespace XER::Jni {

XER::Cache::CacheEntry CacheEntryFromJson(const Json& in) {
    return XER::Cache::CacheManager::Instance().EntryFor(
        StringAt(in, "scope", "default"), StringAt(in, "key", "default"), StringAt(in, "name", StringAt(in, "entry", "data")));
}

Json InvokeCache(const std::string& op, const Json& in) {
    auto& cache = XER::Cache::CacheManager::Instance();
    const auto entry = CacheEntryFromJson(in);
    const bool temporary = BoolAt(in, "temporary") || StringAt(in, "storage") == "temporary";
    XER::Cache::CacheStorage& storage = temporary ? static_cast<XER::Cache::CacheStorage&>(cache.Temporary())
                                                 : static_cast<XER::Cache::CacheStorage&>(cache.Persistent());
    std::string error;
    if (op == "root") return Success(cache.RootDirectory().string());
    if (op == "path") return Success(storage.PathFor(entry).string());
    if (op == "exists") return Success(storage.Exists(entry));
    if (op == "remove") {
        if (!storage.Remove(entry, &error)) return Failure(error);
        return Success(true);
    }
    if (op == "writeText") {
        if (!storage.WriteText(entry, StringAt(in, "text"), &error)) return Failure(error);
        return Success(true);
    }
    if (op == "readText") {
        std::string text;
        if (!storage.ReadText(entry, &text, &error)) return Failure(error);
        return Success(text);
    }
    if (op == "writeBase64") {
        std::string decoded;
        if (!absl::Base64Unescape(StringAt(in, "data"), &decoded)) return Failure("invalid base64 field: data");
        const std::vector<std::uint8_t> bytes(decoded.begin(), decoded.end());
        if (!storage.WriteBinary(entry, bytes, &error)) return Failure(error);
        return Success(true);
    }
    if (op == "readBase64") {
        std::vector<std::uint8_t> bytes;
        if (!storage.ReadBinary(entry, &bytes, &error)) return Failure(error);
        return Success(BytesToBase64(bytes));
    }
    return Failure("unknown cache operation: " + op);
}

}  // namespace XER::Jni
