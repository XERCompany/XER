#include "content/archive/archive_manager.h"
#include <absl/strings/escaping.h>
#include <cstdint>
#include <optional>
#include <vector>

#include "xer_jni_common.h"

namespace XER::Jni {

XER::Content::Archive::PasswordProvider PasswordProviderFromJson(const Json& in) {
    const std::string password = StringAt(in, "password");
    if (password.empty()) return {};
    return [password](const std::string&) { return std::optional<std::string>(password); };
}

Json InvokeArchive(const std::string& op, const Json& in) {
    using XER::Content::Archive::ArchiveManager;
    const std::string path = StringAt(in, "path");
    const auto provider = PasswordProviderFromJson(in);
    std::string error;
    if (op == "create") {
        if (!ArchiveManager::Create(path, &error, provider)) return Failure(error);
        return Success(true);
    }
    if (op == "probe") {
        XER::Content::Archive::ArchiveInfo info;
        if (!ArchiveManager::Probe(path, &info, &error, provider)) return Failure(error);
        Json out = Json::MakeObject();
        out["format"] = info.format;
        out["compression"] = info.compression;
        out["encrypted"] = info.encrypted;
        out["entryCount"] = info.entry_count;
        out["fileSize"] = static_cast<uint64_t>(info.file_size);
        return Success(out);
    }
    if (op == "list") {
        std::vector<XER::Content::Archive::ArchiveEntryInfo> entries;
        if (!ArchiveManager::List(path, &entries, &error, provider)) return Failure(error);
        Json out = Json::MakeArray();
        for (const auto& entry : entries) {
            Json e = Json::MakeObject();
            e["path"] = entry.path;
            e["isDirectory"] = entry.is_dir;
            e["isSymlink"] = entry.is_symlink;
            e["size"] = entry.size;
            e["mtime"] = entry.mtime;
            out.Push(std::move(e));
        }
        return Success(out);
    }
    if (op == "extract") {
        int64_t extracted = 0;
        if (!ArchiveManager::Extract(path, StringAt(in, "destDir"), StringsFromJson(in["entries"]), &extracted, &error, provider)) return Failure(error);
        return Success(extracted);
    }
    if (op == "readEntry") {
        std::string data;
        if (!ArchiveManager::ReadEntry(path, StringAt(in, "entry"), &data, &error, provider)) return Failure(error);
        std::string encoded;
        absl::Base64Escape(data, &encoded);
        return Success(encoded);
    }
    if (op == "removeEntries") {
        int64_t removed = 0;
        if (!ArchiveManager::RemoveEntries(path, StringsFromJson(in["entries"]), &removed, &error, provider)) return Failure(error);
        return Success(removed);
    }
    if (op == "addFiles") {
        std::vector<XER::Content::Archive::AddItem> items;
        if (in.Has("items") && in["items"].IsArray()) {
            for (const auto& item : in["items"].AsArray()) {
                items.push_back({StringAt(item, "diskPath"), StringAt(item, "archivePath")});
            }
        } else {
            items.push_back({StringAt(in, "diskPath"), StringAt(in, "archivePath")});
        }
        int64_t added = 0;
        if (!ArchiveManager::AddFiles(path, items, &added, &error, provider)) return Failure(error);
        return Success(added);
    }
    return Failure("unknown archive operation: " + op);
}

}  // namespace XER::Jni
