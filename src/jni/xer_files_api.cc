#include <absl/strings/escaping.h>
#include <filesystem>
#include <system_error>

#include "xer_jni_common.h"

namespace XER::Jni {

Json FileEntryJson(const std::filesystem::directory_entry& entry) {
    std::error_code ec;
    Json out = Json::MakeObject();
    out["path"] = entry.path().string();
    out["name"] = entry.path().filename().string();
    out["isFile"] = entry.is_regular_file(ec);
    out["isDirectory"] = entry.is_directory(ec);
    if (entry.is_regular_file(ec)) out["size"] = static_cast<uint64_t>(entry.file_size(ec));
    return out;
}

Json InvokeFiles(const std::string& op, const Json& in) {
    namespace FS = std::filesystem;
    const std::string path = StringAt(in, "path");
    std::error_code ec;
    if (op == "exists") return Success(FS::exists(path, ec));
    if (op == "isFile") return Success(FS::is_regular_file(path, ec));
    if (op == "isDirectory") return Success(FS::is_directory(path, ec));
    if (op == "size") return Success(static_cast<uint64_t>(FS::file_size(path, ec)));
    if (op == "delete") {
        const bool existed = FS::exists(path, ec);
        if (!existed) return Success(false);
        return Success(FS::remove_all(path, ec) > 0 && !ec);
    }
    if (op == "mkdirs") {
        const bool ok = FS::create_directories(path, ec) || FS::exists(path);
        if (!ok || ec) return Failure(ec.message());
        return Success(true);
    }
    if (op == "list") {
        Json entries = Json::MakeArray();
        FS::directory_iterator it(path, ec);
        if (ec) return Failure(ec.message());
        for (const auto& entry : it) entries.Push(FileEntryJson(entry));
        return Success(entries);
    }
    if (op == "copy") {
        FS::copy(path, StringAt(in, "target"), FS::copy_options::recursive | FS::copy_options::overwrite_existing, ec);
        if (ec) return Failure(ec.message());
        return Success(true);
    }
    if (op == "rename") {
        FS::rename(path, StringAt(in, "target"), ec);
        if (ec) return Failure(ec.message());
        return Success(true);
    }

    std::string data;
    std::string error;
    if (op == "readText") {
        if (!ReadFileBytes(path, &data, &error)) return Failure(error);
        return Success(data);
    }
    if (op == "readBase64") {
        if (!ReadFileBytes(path, &data, &error)) return Failure(error);
        std::string encoded;
        absl::Base64Escape(data, &encoded);
        return Success(encoded);
    }
    if (op == "writeText" || op == "appendText") {
        if (!WriteFileBytes(path, StringAt(in, "text"), op == "appendText", &error)) return Failure(error);
        return Success(true);
    }
    if (op == "writeBase64") {
        std::string decoded;
        if (!absl::Base64Unescape(StringAt(in, "data"), &decoded)) return Failure("invalid base64 input");
        if (!WriteFileBytes(path, decoded, false, &error)) return Failure(error);
        return Success(true);
    }
    return Failure("unknown files operation: " + op);
}

}  // namespace XER::Jni
