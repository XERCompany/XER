#include "tz/tz.h"
#include <absl/strings/escaping.h>
#include <cstdint>
#include <map>
#include <vector>

#include "xer_jni_common.h"

namespace XER::Jni {

Json InvokeTz(const std::string& op, const Json& in) {
    namespace TZ = XER::Tz;
    std::string error;
    if (op == "packDir") {
        if (!TZ::TzWriteDir(StringAt(in, "dir"), StringAt(in, "outputPath"), &error)) return Failure(error);
        return Success(true);
    }
    if (op == "write") {
        std::map<std::string, std::vector<std::uint8_t>> files;
        if (!in.Has("files") || !in["files"].IsObject()) return Failure("files object is required");
        for (const auto& [name, value] : in["files"].AsObject()) {
            std::string decoded;
            if (!value.IsString() || !absl::Base64Unescape(value.AsString(), &decoded)) {
                return Failure("files values must be base64 strings: " + name);
            }
            files[name] = std::vector<std::uint8_t>(decoded.begin(), decoded.end());
        }
        if (!TZ::TzWrite(files, StringAt(in, "outputPath"), &error)) return Failure(error);
        return Success(true);
    }
    if (op == "verify") {
        std::vector<std::string> required;
        if (in.Has("required") && in["required"].IsArray()) {
            for (const auto& item : in["required"].AsArray()) {
                if (item.IsString()) required.push_back(item.AsString());
            }
        }
        const auto report = TZ::TzVerify(StringAt(in, "path"), required);
        Json out = Json::MakeObject();
        out["ok"] = report.ok;
        out["errors"] = StringsToJson(report.errors);
        out["warnings"] = StringsToJson(report.warnings);
        out["entries"] = static_cast<uint64_t>(report.entries);
        out["totalBytes"] = report.total_bytes;
        out["text"] = TZ::TzReportText(report);
        return Success(out);
    }
    auto archive = TZ::TzArchive::Open(StringAt(in, "path"), &error);
    if (!archive) return Failure(error);
    if (op == "list") {
        Json out = Json::MakeArray();
        for (const auto& entry : archive->Entries()) {
            Json e = Json::MakeObject();
            e["name"] = entry.name;
            e["offset"] = entry.offset;
            e["size"] = entry.size;
            e["crc32"] = static_cast<uint64_t>(entry.crc32);
            out.Push(std::move(e));
        }
        return Success(out);
    }
    if (op == "readEntry") {
        std::string data;
        if (!archive->Read(StringAt(in, "entry"), &data)) return Failure("TZ entry not found");
        std::string encoded;
        absl::Base64Escape(data, &encoded);
        return Success(encoded);
    }
    return Failure("unknown tz operation: " + op);
}

}  // namespace XER::Jni
