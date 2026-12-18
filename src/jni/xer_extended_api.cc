#include <jni.h>

#include "cache/cache_manager.h"
#include "content/archive/archive_manager.h"
#include "content/hex/hex.h"
#include "content/network/http/http_sync_request.h"
#include "content/passwordgen/password_generator.h"
#include "flux/terminal/terminal_manager.h"
#include "helper/buffer.h"
#include "helper/compression_codec.h"
#include "helper/file_diff.h"
#include "helper/string_utils.h"
#include "image/core/image_descriptor.h"
#include "image/core/pixel_format.h"
#include "image/io/image_loader.h"
#include "image/io/image_saver.h"
#include "image/tools/crop_tool.h"
#include "image/tools/transform_tool.h"
#include "node_graph/node_graph_executor.h"
#include "node_graph/node_graph_serializer.h"
#include "sql/storage/sqlite_database.h"
#include "tz/tz.h"
#include "xer_audio_analyzer.h"
#include "xer_audio_file.h"
#include "xer_audio_player.h"
#include "xer_effect_chain.h"
#include "xer_fx_lab.h"
#include "xer_player_shared.h"
#include "xer_spatial_audio.h"
#include "xer_voice_transform.h"
#include "wrapper/ffmpeg/ffmpeg_engine_bridge.h"
#include "wrapper/skia/skia_engine_bridge.h"

#include <absl/strings/escaping.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <memory>
#include <optional>
#include <sstream>
#include <system_error>

namespace {

using XER::NodeGraph::Json;

std::string ToStdString(JNIEnv* env, jstring value) {
    if (value == nullptr) return {};
    const char* chars = env->GetStringUTFChars(value, nullptr);
    if (chars == nullptr) return {};
    std::string result(chars);
    env->ReleaseStringUTFChars(value, chars);
    return result;
}

jstring ToJString(JNIEnv* env, const std::string& value) {
    return env->NewStringUTF(value.c_str());
}

const Json& EmptyJsonObject() {
    static const Json empty = Json::MakeObject();
    return empty;
}

std::string StringAt(const Json& json, const std::string& key, std::string fallback = {}) {
    return json.IsObject() && json.Has(key) && json[key].IsString() ? json[key].AsString() : fallback;
}

double NumberAt(const Json& json, const std::string& key, double fallback = 0.0) {
    return json.IsObject() && json.Has(key) ? json[key].AsNumber(fallback) : fallback;
}

bool BoolAt(const Json& json, const std::string& key, bool fallback = false) {
    return json.IsObject() && json.Has(key) ? json[key].AsBool(fallback) : fallback;
}

Json Success(Json result = Json::MakeObject()) {
    Json out = Json::MakeObject();
    out["ok"] = true;
    out["result"] = std::move(result);
    return out;
}

Json Failure(const std::string& error) {
    Json out = Json::MakeObject();
    out["ok"] = false;
    out["error"] = error;
    return out;
}

Json StringsToJson(const std::vector<std::string>& values) {
    Json out = Json::MakeArray();
    for (const auto& value : values) out.Push(value);
    return out;
}

std::string BytesToBase64(const std::vector<std::uint8_t>& data) {
    std::string encoded;
    absl::Base64Escape(std::string(reinterpret_cast<const char*>(data.data()), data.size()), &encoded);
    return encoded;
}

bool DecodeBase64Bytes(const Json& in, const std::string& key, std::vector<std::uint8_t>* out, std::string* error) {
    std::string encoded = StringAt(in, key);
    std::string decoded;
    if (!absl::Base64Unescape(encoded, &decoded)) {
        *error = "invalid base64 field: " + key;
        return false;
    }
    out->assign(decoded.begin(), decoded.end());
    return true;
}

Json BytesToJson(const std::string& data) {
    Json out = Json::MakeArray();
    for (const unsigned char byte : data) out.Push(static_cast<int>(byte));
    return out;
}

std::vector<std::string> StringsFromJson(const Json& json) {
    std::vector<std::string> out;
    if (!json.IsArray()) return out;
    for (const auto& item : json.AsArray()) out.push_back(item.AsString());
    return out;
}

bool ReadFileBytes(const std::string& path, std::string* data, std::string* error) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        *error = "cannot open for reading: " + path;
        return false;
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    *data = buffer.str();
    return true;
}

bool WriteFileBytes(const std::string& path, const std::string& data, bool append, std::string* error) {
    std::error_code ec;
    const std::filesystem::path parent = std::filesystem::path(path).parent_path();
    if (!parent.empty()) std::filesystem::create_directories(parent, ec);
    std::ofstream out(path, std::ios::binary | (append ? std::ios::app : std::ios::trunc));
    if (!out) {
        *error = "cannot open for writing: " + path;
        return false;
    }
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
    if (!out.good()) {
        *error = "write failed: " + path;
        return false;
    }
    return true;
}

Json InvokeText(const std::string& op, const Json& in) {
    namespace S = XER::Helper::String;
    const std::string text = StringAt(in, "text");
    if (op == "normalize") return Success(S::NormalizeUtf8(text));
    if (op == "trim") return Success(S::TrimAsciiWhitespaceCopy(text));
    if (op == "lower") return Success(S::ToLowerAscii(text));
    if (op == "upper") return Success(S::ToUpperAscii(text));
    if (op == "canonicalToken") return Success(S::CanonicalizeToken(text));
    if (op == "default") return Success(S::DefaultString(text, StringAt(in, "fallback")));
    if (op == "keyValueLine") return Success(S::BuildKeyValueLine(StringAt(in, "key"), StringAt(in, "value")));
    if (op == "isBlank") return Success(S::IsBlank(text));
    if (op == "equalsIgnoreCase") return Success(S::EqualsIgnoreAsciiCase(text, StringAt(in, "other")));
    if (op == "startsWith") return Success(S::StartsWith(text, StringAt(in, "prefix")));
    if (op == "endsWith") return Success(S::EndsWith(text, StringAt(in, "suffix")));
    if (op == "split") return Success(StringsToJson(S::Split(text, StringAt(in, "delimiter", ",").empty() ? ',' : StringAt(in, "delimiter", ",")[0])));
    if (op == "splitLines") return Success(StringsToJson(S::SplitLines(text)));
    if (op == "join") return Success(S::Join(StringsFromJson(in["parts"]), StringAt(in, "separator")));
    if (op == "replaceAll") return Success(S::ReplaceAll(text, StringAt(in, "from"), StringAt(in, "to")));
    return Failure("unknown text operation: " + op);
}

Json InvokeEncoding(const std::string& op, const Json& in) {
    const std::string data = StringAt(in, "data");
    if (op == "hexEncode") return Success(XER::Content::Hex::Encode(data, BoolAt(in, "upper")));
    if (op == "hexDump") return Success(XER::Content::Hex::Dump(data, static_cast<int>(NumberAt(in, "bytesPerLine", 16))));
    if (op == "hexDecode") {
        std::string decoded;
        std::string error;
        if (!XER::Content::Hex::Decode(data, &decoded, &error)) return Failure(error);
        return Success(BytesToJson(decoded));
    }
    if (op == "base64Encode") {
        std::string encoded;
        absl::Base64Escape(data, &encoded);
        return Success(encoded);
    }
    if (op == "base64Decode") {
        std::string decoded;
        if (!absl::Base64Unescape(data, &decoded)) return Failure("invalid base64 input");
        return Success(BytesToJson(decoded));
    }
    return Failure("unknown encoding operation: " + op);
}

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

Json NetResponseToJson(const XER::Network::Http::SyncResponse& response) {
    Json out = Json::MakeObject();
    out["status"] = static_cast<int64_t>(response.status);
    out["transportOk"] = response.transport_ok;
    out["error"] = response.error;
    Json headers = Json::MakeObject();
    for (const auto& [name, value] : response.headers) headers[name] = value;
    out["headers"] = headers;
    std::string encoded;
    absl::Base64Escape(response.body, &encoded);
    out["bodyBase64"] = encoded;
    return out;
}

Json InvokeNetwork(const std::string& op, const Json& in) {
    std::string method;
    std::string body;
    if (op == "request") {
        method = StringAt(in, "method", "GET");
        body = StringAt(in, "body");
        const std::string encoded_body = StringAt(in, "bodyBase64");
        if (!encoded_body.empty() && !absl::Base64Unescape(encoded_body, &body)) {
            return Failure("invalid base64 field: bodyBase64");
        }
    } else if (op == "get") {
        method = "GET";
    } else if (op == "post") {
        method = "POST";
        body = StringAt(in, "body");
    } else if (op == "head") {
        method = "HEAD";
    } else {
        return Failure("unknown network operation: " + op);
    }
    std::vector<std::string> headers;
    if (in.Has("contentType") && in["contentType"].IsString()) {
        headers.push_back("Content-Type: " + StringAt(in, "contentType"));
    }
    if (in.Has("headers") && in["headers"].IsArray()) {
        for (const auto& header : in["headers"].AsArray()) {
            if (header.IsString()) headers.push_back(header.AsString());
        }
    }
    const auto response = XER::Network::Http::SyncRequest(
        method, StringAt(in, "url"), body, headers,
        static_cast<long>(NumberAt(in, "timeoutMs", 60000)),
        StringAt(in, "userAgent", "XER-Android/1.0"));
    if (!response.transport_ok) return Failure(response.error);
    return Success(NetResponseToJson(response));
}

XER::SQL::Content::Value SqlValueFromJson(const Json& value) {
    using XER::SQL::Content::Blob;
    using XER::SQL::Content::Value;
    if (value.IsNull()) return Value(std::monostate{});
    if (value.IsBool()) return Value(static_cast<std::int64_t>(value.AsBool() ? 1 : 0));
    if (value.IsNumber()) {
        const double number = value.AsNumber();
        const auto integer = static_cast<std::int64_t>(number);
        if (static_cast<double>(integer) == number) return Value(integer);
        return Value(number);
    }
    if (value.IsString()) return Value(value.AsString());
    if (value.IsObject() && value.Has("blobBase64")) {
        std::string decoded;
        if (!absl::Base64Unescape(StringAt(value, "blobBase64"), &decoded)) return Value(std::monostate{});
        return Value(Blob(decoded.begin(), decoded.end()));
    }
    return Value(std::monostate{});
}

Json SqlValueToJson(const XER::SQL::Content::Value& value) {
    if (std::holds_alternative<std::monostate>(value)) return Json(nullptr);
    if (const auto* integer = std::get_if<std::int64_t>(&value)) return Json(*integer);
    if (const auto* real = std::get_if<double>(&value)) return Json(*real);
    if (const auto* text = std::get_if<std::string>(&value)) return Json(*text);
    const auto& blob = std::get<XER::SQL::Content::Blob>(value);
    std::string encoded;
    absl::Base64Escape(std::string(reinterpret_cast<const char*>(blob.data()), blob.size()), &encoded);
    Json out = Json::MakeObject();
    out["blobBase64"] = encoded;
    return out;
}

Json InvokeSql(const std::string& op, const Json& in) {
    using XER::SQL::Content::Value;
    using XER::SQL::Storage::Row;
    using XER::SQL::Storage::SQLiteDatabase;
    std::string error;
    auto database = SQLiteDatabase::Open(StringAt(in, "path"), &error);
    if (!database) return Failure(error);
    std::vector<Value> parameters;
    if (in.Has("parameters") && in["parameters"].IsArray()) {
        for (const auto& parameter : in["parameters"].AsArray()) {
            parameters.push_back(SqlValueFromJson(parameter));
        }
    }
    if (op == "execute") {
        if (!database->Execute(StringAt(in, "sql"), parameters, &error)) return Failure(error);
        Json out = Json::MakeObject();
        out["changes"] = database->Changes();
        out["lastInsertRowId"] = database->LastInsertRowId();
        return Success(out);
    }
    if (op == "query") {
        std::vector<Row> rows;
        if (!database->Query(StringAt(in, "sql"), parameters, rows, &error)) return Failure(error);
        Json result = Json::MakeArray();
        for (const auto& row : rows) {
            Json columns = Json::MakeArray();
            for (const auto& value : row.columns) columns.Push(SqlValueToJson(value));
            result.Push(std::move(columns));
        }
        return Success(result);
    }
    return Failure("unknown sql operation: " + op);
}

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

XER::Cache::CacheEntry CacheEntryFromJson(const Json& in) {
    return XER::Cache::CacheManager::Instance().EntryFor(
        StringAt(in, "scope", "default"), StringAt(in, "key", "default"), StringAt(in, "name", StringAt(in, "entry", "data")));
}

XER::Flux::Terminal::OutputStream TerminalStreamFromJson(const Json& in) {
    return StringAt(in, "stream") == "stderr" ? XER::Flux::Terminal::OutputStream::kStderr
                                              : XER::Flux::Terminal::OutputStream::kStdout;
}

Json InvokeTerminal(const std::string& op, const Json& in) {
    auto& terminal = XER::Flux::Terminal::TerminalManager::Instance();
    const auto stream = TerminalStreamFromJson(in);
    if (op == "write") {
        terminal.Write(stream, StringAt(in, "text"));
        return Success(true);
    }
    if (op == "writeLine") {
        terminal.WriteLine(stream, StringAt(in, "text"));
        return Success(true);
    }
    if (op == "flush") {
        terminal.Flush(stream);
        return Success(true);
    }
    if (op == "reset") {
        if (in.Has("stream")) terminal.ResetBuffer(stream);
        else terminal.ResetBuffer();
        return Success(true);
    }
    if (op == "snapshot") return Success(terminal.Snapshot(stream));
    if (op == "snapshotPlainText") return Success(terminal.SnapshotPlainText(stream));
    return Failure("unknown terminal operation: " + op);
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

bool BufferFromJson(const Json& in, const std::string& key, XER::Helper::Buffer::Bytes* out, std::string* error) {
    std::vector<std::uint8_t> bytes;
    if (!DecodeBase64Bytes(in, key, &bytes, error)) return false;
    *out = std::move(bytes);
    return true;
}

Json InvokeBuffer(const std::string& op, const Json& in) {
    using Buffer = XER::Helper::Buffer;
    std::string error;
    Buffer::Bytes bytes;
    if (!BufferFromJson(in, "dataBase64", &bytes, &error)) return Failure(error);
    if (op == "hexEncode") return Success(Buffer::HexEncode(bytes));
    if (op == "concat") {
        std::vector<Buffer::ConstSpan> segments;
        segments.emplace_back(bytes.data(), bytes.size());
        std::vector<Buffer::Bytes> owned;
        if (in.Has("segmentsBase64") && in["segmentsBase64"].IsArray()) {
            for (const auto& item : in["segmentsBase64"].AsArray()) {
                std::string decoded;
                if (!item.IsString() || !absl::Base64Unescape(item.AsString(), &decoded)) {
                    return Failure("segmentsBase64 entries must be base64 strings");
                }
                owned.emplace_back(decoded.begin(), decoded.end());
            }
            for (const auto& segment : owned) segments.emplace_back(segment.data(), segment.size());
        }
        return Success(BytesToBase64(Buffer::Concat(segments)));
    }
    if (op == "slice") {
        const auto out = Buffer::Slice(bytes,
            static_cast<Buffer::SizeType>(NumberAt(in, "start")),
            in.Has("end") ? static_cast<Buffer::SizeType>(NumberAt(in, "end")) : std::numeric_limits<Buffer::SizeType>::max());
        return Success(BytesToBase64(out));
    }
    if (op == "indexOf" || op == "lastIndexOf" || op == "compare" || op == "equals") {
        Buffer::Bytes needle;
        if (!BufferFromJson(in, "needleBase64", &needle, &error)) return Failure(error);
        if (op == "indexOf") {
            return Success(static_cast<int64_t>(Buffer::IndexOf(bytes, needle, static_cast<Buffer::SizeType>(NumberAt(in, "offset")))));
        }
        if (op == "lastIndexOf") {
            const auto offset = in.Has("offset") ? static_cast<Buffer::SizeType>(NumberAt(in, "offset"))
                                                : std::numeric_limits<Buffer::SizeType>::max();
            return Success(static_cast<int64_t>(Buffer::LastIndexOf(bytes, needle, offset)));
        }
        if (op == "compare") return Success(Buffer::Compare(bytes, needle));
        return Success(Buffer::Equals(bytes, needle));
    }
    if (op == "swap16" || op == "swap32" || op == "swap64") {
        const bool ok = op == "swap16" ? Buffer::Swap16(bytes, &error)
                        : op == "swap32" ? Buffer::Swap32(bytes, &error)
                                         : Buffer::Swap64(bytes, &error);
        if (!ok) return Failure(error);
        return Success(BytesToBase64(bytes));
    }
    if (op == "utf8") return Success(Buffer::ToString(bytes, BoolAt(in, "normalize")));
    return Failure("unknown buffer operation: " + op);
}

Json InvokeCompression(const std::string& op, const Json& in) {
    if (op == "compressText") {
        const auto compressed = XER::Common::CompressionCodec::Compress(StringAt(in, "text"));
        if (!compressed) return Failure("zlib compression failed");
        std::string encoded;
        absl::Base64Escape(std::string(reinterpret_cast<const char*>(compressed->data()), compressed->size()), &encoded);
        return Success(encoded);
    }
    if (op == "decompressText") {
        std::string compressed;
        if (!absl::Base64Unescape(StringAt(in, "data"), &compressed)) return Failure("invalid base64 input");
        std::vector<std::uint8_t> bytes(compressed.begin(), compressed.end());
        const auto decompressed = XER::Common::CompressionCodec::DecompressToString(bytes);
        if (!decompressed) return Failure("zlib decompression failed");
        return Success(*decompressed);
    }
    return Failure("unknown compression operation: " + op);
}

Json InvokeDiff(const std::string& op, const Json& in) {
    if (op != "text") return Failure("unknown diff operation: " + op);
    XER::Helper::FileDiff diff(StringAt(in, "before"), StringAt(in, "after"));
    const auto& result = diff.returnDiffFile();
    Json out = Json::MakeObject();
    out["equal"] = result.equal;
    out["addedCount"] = static_cast<uint64_t>(result.added_count);
    out["removedCount"] = static_cast<uint64_t>(result.removed_count);
    out["addedLines"] = StringsToJson(result.added_lines);
    out["removedLines"] = StringsToJson(result.removed_lines);
    Json operations = Json::MakeArray();
    for (const auto& operation : result.operations) {
        Json item = Json::MakeObject();
        item["type"] = operation.type == XER::Helper::FileDiffOperationType::Added ? "added" : "removed";
        item["line"] = operation.line;
        operations.Push(std::move(item));
    }
    out["operations"] = operations;
    return Success(out);
}

Json InvokePasswords(const std::string& op, const Json&) {
    using XER::Content::PasswordGen::PasswordGenerator;
    using XER::Content::PasswordGen::Policy;
    if (op == "generate") {
        Policy policy;
        return Success(PasswordGenerator::Generate(policy).password);
    }
    if (op == "generateWithPolicy") {
        return Failure("use generate with length/lower/upper/digits/symbols fields");
    }
    if (op == "presets") {
        Json presets = Json::MakeArray();
        for (const auto& preset : PasswordGenerator::Presets()) {
            Json p = Json::MakeObject();
            p["name"] = preset.name;
            p["length"] = static_cast<uint64_t>(preset.policy.length);
            p["lower"] = preset.policy.use_lower;
            p["upper"] = preset.policy.use_upper;
            p["digits"] = preset.policy.use_digits;
            p["symbols"] = preset.policy.use_symbols;
            presets.Push(std::move(p));
        }
        return Success(presets);
    }
    if (op == "strength") {
        return Failure("strength requires password field");
    }
    return Failure("unknown passwords operation: " + op);
}

Json InvokePasswordsWithInput(const std::string& op, const Json& in) {
    using XER::Content::PasswordGen::PasswordGenerator;
    using XER::Content::PasswordGen::Policy;
    if (op == "generate") {
        Policy policy;
        policy.length = static_cast<std::size_t>(NumberAt(in, "length", 20));
        policy.use_lower = BoolAt(in, "lower", true);
        policy.use_upper = BoolAt(in, "upper", true);
        policy.use_digits = BoolAt(in, "digits", true);
        policy.use_symbols = BoolAt(in, "symbols", true);
        policy.exclude_ambiguous = BoolAt(in, "excludeAmbiguous", true);
        policy.guaranteed_classes = BoolAt(in, "guaranteedClasses", true);
        policy.custom_symbols = StringAt(in, "customSymbols");
        const auto result = PasswordGenerator::Generate(policy);
        if (!result.ok) return Failure(result.error);
        return Success(result.password);
    }
    if (op == "strength") {
        return Success(PasswordGenerator::IsStrongEnough(StringAt(in, "password"), static_cast<std::size_t>(NumberAt(in, "minLength", 12))));
    }
    return InvokePasswords(op, in);
}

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

bool LoadGraphPayload(const Json& in, XER::NodeGraph::Graph* graph, std::string* error) {
    const Json& graph_json = in.Has("graph") ? in["graph"] : in;
    return XER::NodeGraph::GraphFromJson(graph_json, graph, error);
}

Json NamedItemsToJson(const std::vector<XER::Bridge::FFmpeg::NamedItem>& items) {
    Json out = Json::MakeArray();
    for (const auto& item : items) {
        Json j = Json::MakeObject();
        j["name"] = item.name;
        j["description"] = item.description;
        out.Push(std::move(j));
    }
    return out;
}

Json MetadataToJson(const std::vector<XER::Bridge::FFmpeg::MetadataEntry>& metadata) {
    Json out = Json::MakeObject();
    for (const auto& item : metadata) out[item.key] = item.value;
    return out;
}

Json MediaInfoToJson(const XER::Bridge::FFmpeg::MediaInfo& info) {
    Json out = Json::MakeObject();
    out["path"] = info.path;
    out["formatName"] = info.format_name;
    out["formatLongName"] = info.format_long_name;
    out["duration"] = info.duration;
    out["startTime"] = info.start_time;
    out["size"] = info.size;
    out["bitRate"] = info.bit_rate;
    out["streamCount"] = info.stream_count;
    out["metadata"] = MetadataToJson(info.metadata);
    Json streams = Json::MakeArray();
    for (const auto& stream : info.streams) {
        Json s = Json::MakeObject();
        s["index"] = stream.index;
        s["mediaType"] = stream.media_type;
        s["codecName"] = stream.codec_name;
        s["codecLongName"] = stream.codec_long_name;
        s["width"] = stream.width;
        s["height"] = stream.height;
        s["sampleRate"] = stream.sample_rate;
        s["channels"] = stream.channels;
        s["channelLayout"] = stream.channel_layout;
        s["sampleFormat"] = stream.sample_format;
        s["pixelFormat"] = stream.pixel_format;
        s["timeBaseNum"] = stream.time_base_num;
        s["timeBaseDen"] = stream.time_base_den;
        s["duration"] = stream.duration;
        s["startTime"] = stream.start_time;
        s["bitRate"] = stream.bit_rate;
        s["frameCount"] = stream.frame_count;
        s["language"] = stream.language;
        s["attachedPic"] = stream.attached_pic;
        s["metadata"] = MetadataToJson(stream.metadata);
        streams.Push(std::move(s));
    }
    out["streams"] = streams;
    return out;
}

Json InvokeMedia(const std::string& op, const Json& in) {
    namespace FF = XER::Bridge::FFmpeg;
    std::string error;
    if (op == "summary") return Success(FF::Summary());
    if (op == "configuration") return Success(FF::Configuration());
    if (op == "license") return Success(FF::License());
    if (op == "inputFormats") return Success(NamedItemsToJson(FF::InputFormats()));
    if (op == "outputFormats") return Success(NamedItemsToJson(FF::OutputFormats()));
    if (op == "bitstreamFilters") return Success(NamedItemsToJson(FF::BitstreamFilters()));
    if (op == "protocols") {
        Json out = Json::MakeArray();
        for (const auto& protocol : FF::Protocols()) {
            Json p = Json::MakeObject();
            p["name"] = protocol.name;
            p["input"] = protocol.input;
            p["output"] = protocol.output;
            out.Push(std::move(p));
        }
        return Success(out);
    }
    if (op == "codecs") {
        Json out = Json::MakeArray();
        for (const auto& codec : FF::Codecs()) {
            Json c = Json::MakeObject();
            c["name"] = codec.name;
            c["longName"] = codec.long_name;
            c["mediaType"] = codec.media_type;
            c["encoder"] = codec.encoder;
            c["decoder"] = codec.decoder;
            c["intraOnly"] = codec.intra_only;
            c["lossy"] = codec.lossy;
            c["lossless"] = codec.lossless;
            out.Push(std::move(c));
        }
        return Success(out);
    }
    if (op == "filters") {
        Json out = Json::MakeArray();
        for (const auto& filter : FF::Filters()) {
            Json f = Json::MakeObject();
            f["name"] = filter.name;
            f["description"] = filter.description;
            f["dynamicInputs"] = filter.dynamic_inputs;
            f["dynamicOutputs"] = filter.dynamic_outputs;
            f["timelineSupport"] = filter.timeline_support;
            out.Push(std::move(f));
        }
        return Success(out);
    }
    if (op == "probe") {
        FF::MediaInfo info;
        if (!FF::ProbeMedia(StringAt(in, "path", StringAt(in, "inputPath")), &info, &error)) return Failure(error);
        return Success(MediaInfoToJson(info));
    }
    if (op == "readPackets") {
        std::vector<FF::PacketInfo> packets;
        if (!FF::ReadPackets(StringAt(in, "path", StringAt(in, "inputPath")),
                             static_cast<int>(NumberAt(in, "maxPackets", 256)), &packets, &error)) return Failure(error);
        Json out = Json::MakeArray();
        for (const auto& packet : packets) {
            Json p = Json::MakeObject();
            p["streamIndex"] = packet.stream_index;
            p["mediaType"] = packet.media_type;
            p["pts"] = packet.pts;
            p["dts"] = packet.dts;
            p["duration"] = packet.duration;
            p["pos"] = packet.pos;
            p["size"] = packet.size;
            p["keyFrame"] = packet.key_frame;
            p["corrupt"] = packet.corrupt;
            out.Push(std::move(p));
        }
        return Success(out);
    }
    if (op == "decodeVideo") {
        std::vector<FF::VideoFrameInfo> frames;
        if (!FF::DecodeVideoFrames(StringAt(in, "path", StringAt(in, "inputPath")),
                                   static_cast<int>(NumberAt(in, "streamIndex", -1)),
                                   static_cast<int>(NumberAt(in, "maxFrames", 1)), &frames, &error)) return Failure(error);
        Json out = Json::MakeArray();
        for (const auto& frame : frames) {
            Json f = Json::MakeObject();
            f["streamIndex"] = frame.stream_index;
            f["width"] = frame.width;
            f["height"] = frame.height;
            f["pixelFormat"] = frame.pixel_format;
            f["pictureType"] = frame.picture_type;
            f["pts"] = frame.pts;
            f["duration"] = frame.duration;
            f["keyFrame"] = frame.key_frame;
            if (BoolAt(in, "includeData")) f["dataBase64"] = BytesToBase64(frame.data);
            out.Push(std::move(f));
        }
        return Success(out);
    }
    if (op == "decodeAudio") {
        std::vector<FF::AudioFrameInfo> frames;
        if (!FF::DecodeAudioFrames(StringAt(in, "path", StringAt(in, "inputPath")),
                                   static_cast<int>(NumberAt(in, "streamIndex", -1)),
                                   static_cast<int>(NumberAt(in, "maxFrames", 1)), &frames, &error)) return Failure(error);
        Json out = Json::MakeArray();
        for (const auto& frame : frames) {
            Json f = Json::MakeObject();
            f["streamIndex"] = frame.stream_index;
            f["sampleRate"] = frame.sample_rate;
            f["channels"] = frame.channels;
            f["channelLayout"] = frame.channel_layout;
            f["sampleCount"] = frame.sample_count;
            f["planar"] = frame.planar;
            f["sampleFormat"] = frame.sample_format;
            f["pts"] = frame.pts;
            if (BoolAt(in, "includeData")) f["dataBase64"] = BytesToBase64(frame.data);
            out.Push(std::move(f));
        }
        return Success(out);
    }
    if (op == "remux") {
        if (!FF::RemuxCopy(StringAt(in, "inputPath"), StringAt(in, "outputPath"), &error)) return Failure(error);
        return Success(true);
    }
    if (op == "transcode") {
        FF::TranscodingParams params;
        params.input_path = StringAt(in, "inputPath");
        params.output_path = StringAt(in, "outputPath");
        params.video_codec = StringAt(in, "videoCodec");
        params.audio_codec = StringAt(in, "audioCodec");
        params.video_bitrate = static_cast<int>(NumberAt(in, "videoBitrate"));
        params.audio_bitrate = static_cast<int>(NumberAt(in, "audioBitrate"));
        params.width = static_cast<int>(NumberAt(in, "width"));
        params.height = static_cast<int>(NumberAt(in, "height"));
        params.sample_rate = static_cast<int>(NumberAt(in, "sampleRate"));
        params.channels = static_cast<int>(NumberAt(in, "channels"));
        if (!FF::Transcode(params, &error)) return Failure(error);
        return Success(true);
    }
    if (op == "filterGraph") {
        if (!FF::RunFilterGraph(StringAt(in, "inputPath"), StringAt(in, "outputPath"), StringAt(in, "filterGraph"), &error)) return Failure(error);
        return Success(true);
    }
    if (op == "extractStream") {
        if (!FF::ExtractStream(StringAt(in, "inputPath"), static_cast<int>(NumberAt(in, "streamIndex")), StringAt(in, "outputPath"), &error)) return Failure(error);
        return Success(true);
    }
    if (op == "imageToJpeg") {
        if (!FF::ImageToJpeg(StringAt(in, "inputPath"), StringAt(in, "outputPath"), static_cast<int>(NumberAt(in, "maxSize")), &error)) return Failure(error);
        return Success(true);
    }
    return Failure("unknown media operation: " + op);
}

std::vector<std::uint8_t> PixelsToBytes(const std::vector<uint32_t>& pixels) {
    std::vector<std::uint8_t> out(pixels.size() * 4);
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        out[i * 4 + 0] = static_cast<std::uint8_t>(pixels[i] & 0xff);
        out[i * 4 + 1] = static_cast<std::uint8_t>((pixels[i] >> 8) & 0xff);
        out[i * 4 + 2] = static_cast<std::uint8_t>((pixels[i] >> 16) & 0xff);
        out[i * 4 + 3] = static_cast<std::uint8_t>((pixels[i] >> 24) & 0xff);
    }
    return out;
}

bool PixelsFromJson(const Json& in, std::vector<uint32_t>* pixels, int* width, int* height, std::string* error) {
    std::vector<std::uint8_t> bytes;
    if (!DecodeBase64Bytes(in, "pixelsBase64", &bytes, error)) return false;
    if (bytes.size() % 4 != 0) {
        *error = "pixelsBase64 length is not divisible by 4";
        return false;
    }
    *width = static_cast<int>(NumberAt(in, "width"));
    *height = static_cast<int>(NumberAt(in, "height"));
    if (*width <= 0 || *height <= 0 || static_cast<std::size_t>(*width) * static_cast<std::size_t>(*height) * 4 != bytes.size()) {
        *error = "width/height do not match pixelsBase64 length";
        return false;
    }
    pixels->resize(bytes.size() / 4);
    for (std::size_t i = 0; i < pixels->size(); ++i) {
        (*pixels)[i] = static_cast<uint32_t>(bytes[i * 4]) |
                       (static_cast<uint32_t>(bytes[i * 4 + 1]) << 8) |
                       (static_cast<uint32_t>(bytes[i * 4 + 2]) << 16) |
                       (static_cast<uint32_t>(bytes[i * 4 + 3]) << 24);
    }
    return true;
}

Json PixelsResultJson(const std::vector<uint32_t>& pixels, int width, int height) {
    Json out = Json::MakeObject();
    out["width"] = width;
    out["height"] = height;
    out["pixelsBase64"] = BytesToBase64(PixelsToBytes(pixels));
    return out;
}

uint32_t ColorFromJson(const Json& in, const std::string& key, uint32_t fallback = 0) {
    const std::string value = StringAt(in, key);
    uint32_t color = fallback;
    if (!value.empty() && XER::Bridge::Skia::ParseColorHex(value, &color)) return color;
    return static_cast<uint32_t>(NumberAt(in, key, fallback));
}

Json InvokeSkia(const std::string& op, const Json& in) {
    namespace SK = XER::Bridge::Skia;
    std::string error;
    if (op == "summary") return Success(SK::Summary());
    if (op == "version") return Success(SK::Version());
    if (op == "available") return Success(SK::IsAvailable());
    if (op == "capabilities") {
        Json out = Json::MakeObject();
        out["available"] = SK::IsAvailable();
        out["nativeIncludes"] = SK::HasNativeIncludes();
        out["nativeRaster"] = SK::HasNativeRaster();
        out["functions"] = StringsToJson(SK::ExportedFunctionNames());
        return Success(out);
    }
    if (op == "parseColor") {
        uint32_t color = 0;
        if (!SK::ParseColorHex(StringAt(in, "color"), &color)) return Failure("invalid color hex");
        return Success(static_cast<uint64_t>(color));
    }
    if (op == "colorToHex") {
        return Success(SK::ColorToHex(ColorFromJson(in, "color"), BoolAt(in, "includeAlpha", true)));
    }
    if (op == "decodeFile") {
        std::string bytes;
        if (!ReadFileBytes(StringAt(in, "path"), &bytes, &error)) return Failure(error);
        int width = 0;
        int height = 0;
        std::vector<uint32_t> pixels;
        std::vector<std::uint8_t> input(bytes.begin(), bytes.end());
        if (!SK::DecodeImage(input, &width, &height, &pixels)) return Failure("Skia image decode failed");
        return Success(PixelsResultJson(pixels, width, height));
    }
    if (op == "encodePngFile" || op == "encodeJpegFile") {
        int width = 0;
        int height = 0;
        std::vector<uint32_t> pixels;
        if (!PixelsFromJson(in, &pixels, &width, &height, &error)) return Failure(error);
        std::vector<std::uint8_t> encoded;
        const bool ok = op == "encodePngFile"
            ? SK::EncodeImagePNG(pixels, width, height, &encoded)
            : SK::EncodeImageJPEG(pixels, width, height, static_cast<int>(NumberAt(in, "quality", 90)), &encoded);
        if (!ok) return Failure("Skia image encode failed");
        if (!WriteFileBytes(StringAt(in, "outputPath"), std::string(reinterpret_cast<const char*>(encoded.data()), encoded.size()), false, &error)) return Failure(error);
        return Success(true);
    }

    int width = 0;
    int height = 0;
    std::vector<uint32_t> pixels;
    if (!PixelsFromJson(in, &pixels, &width, &height, &error)) return Failure(error);
    std::vector<uint32_t> out;
    bool ok = false;
    int out_width = width;
    int out_height = height;
    if (op == "scale") {
        out_width = static_cast<int>(NumberAt(in, "newWidth"));
        out_height = static_cast<int>(NumberAt(in, "newHeight"));
        ok = SK::ImageScale(pixels, width, height, out_width, out_height, &out, !BoolAt(in, "nearest"));
    } else if (op == "crop") {
        out_width = static_cast<int>(NumberAt(in, "cropWidth"));
        out_height = static_cast<int>(NumberAt(in, "cropHeight"));
        ok = SK::ImageCrop(pixels, width, height,
            static_cast<int>(NumberAt(in, "x")), static_cast<int>(NumberAt(in, "y")), out_width, out_height, &out);
    } else if (op == "flipHorizontal") {
        ok = SK::ImageFlipH(pixels, width, height, &out);
    } else if (op == "flipVertical") {
        ok = SK::ImageFlipV(pixels, width, height, &out);
    } else if (op == "rotate") {
        ok = SK::ImageRotate(pixels, width, height, NumberAt(in, "degrees"), ColorFromJson(in, "background"), &out, &out_width, &out_height);
    } else if (op == "composite") {
        int src_width = 0;
        int src_height = 0;
        std::vector<uint32_t> src;
        if (!PixelsFromJson(in["source"], &src, &src_width, &src_height, &error)) return Failure(error);
        out = pixels;
        ok = SK::ImageComposite(&out, width, height, src, src_width, src_height,
            static_cast<int>(NumberAt(in, "dx")), static_cast<int>(NumberAt(in, "dy")),
            StringAt(in, "blendMode", "srcOver"), static_cast<float>(NumberAt(in, "alpha", 1.0)));
    } else if (op == "adjustBrightnessContrast") {
        out = pixels;
        ok = SK::AdjustBrightnessContrast(&out, width, height,
            static_cast<int>(NumberAt(in, "brightness")), static_cast<int>(NumberAt(in, "contrast")));
    } else if (op == "adjustHsl") {
        out = pixels;
        ok = SK::AdjustHSL(&out, width, height, NumberAt(in, "hue"), NumberAt(in, "saturation"), NumberAt(in, "lightness"));
    } else if (op == "adjustExposure") {
        out = pixels;
        ok = SK::AdjustExposure(&out, width, height, NumberAt(in, "exposure"), NumberAt(in, "gamma", 1.0));
    } else {
        return Failure("unknown skia operation: " + op);
    }
    if (!ok) return Failure("Skia operation failed: " + op);
    return Success(PixelsResultJson(out, out_width, out_height));
}

std::shared_ptr<image::ImageBuffer> LoadImageOrNull(const Json& in, image::ImageDescriptor* desc) {
    image::ImageLoader loader;
    return loader.Load(StringAt(in, "inputPath", StringAt(in, "path")), *desc);
}

Json ImageMetadataJson(const image::ImageBuffer& img, const image::ImageDescriptor& desc) {
    Json out = Json::MakeObject();
    out["width"] = img.Width();
    out["height"] = img.Height();
    out["format"] = image::PixelFormatName(img.Format());
    out["formatName"] = desc.format_name;
    out["channels"] = desc.channels;
    out["depth"] = desc.depth;
    out["pageCount"] = desc.page_count;
    out["hasAlpha"] = desc.has_alpha;
    out["hdr"] = desc.is_hdr;
    out["dataSize"] = static_cast<uint64_t>(img.DataSize());
    Json metadata = Json::MakeObject();
    for (const auto& [key, value] : desc.metadata) metadata[key] = value;
    out["metadata"] = metadata;
    return out;
}

bool SaveImageOrFalse(const image::ImageBuffer& img, const Json& in) {
    image::ImageSaver saver;
    return saver.Save(img, StringAt(in, "outputPath"), static_cast<int>(NumberAt(in, "quality", 90)));
}

Json InvokeImage(const std::string& op, const Json& in) {
    image::ImageDescriptor desc;
    auto img = LoadImageOrNull(in, &desc);
    if (!img || !img->IsValid()) return Failure("image decode failed: " + StringAt(in, "inputPath", StringAt(in, "path")));
    if (op == "probe") return Success(ImageMetadataJson(*img, desc));

    image::ImageBuffer transformed;
    const image::ImageBuffer* output = img.get();
    if (op == "convert") {
        // No pixel transform: decode through XER decoders and encode through XER savers.
    } else if (op == "resize") {
        transformed = image::TransformTool::Resize(*img, static_cast<int>(NumberAt(in, "width")), static_cast<int>(NumberAt(in, "height")));
        output = &transformed;
    } else if (op == "resizeNearest") {
        transformed = image::TransformTool::ResizeNN(*img, static_cast<int>(NumberAt(in, "width")), static_cast<int>(NumberAt(in, "height")));
        output = &transformed;
    } else if (op == "fit") {
        transformed = image::TransformTool::FitInto(*img, static_cast<int>(NumberAt(in, "maxWidth")), static_cast<int>(NumberAt(in, "maxHeight")));
        output = &transformed;
    } else if (op == "crop") {
        transformed = image::TransformTool::Crop(*img,
            static_cast<int>(NumberAt(in, "x")), static_cast<int>(NumberAt(in, "y")),
            static_cast<int>(NumberAt(in, "width")), static_cast<int>(NumberAt(in, "height")));
        output = &transformed;
    } else if (op == "rotate90") {
        transformed = image::TransformTool::Rotate90(*img);
        output = &transformed;
    } else if (op == "rotate180") {
        transformed = image::TransformTool::Rotate180(*img);
        output = &transformed;
    } else if (op == "rotate270") {
        transformed = image::TransformTool::Rotate270(*img);
        output = &transformed;
    } else if (op == "flipHorizontal") {
        transformed = image::TransformTool::FlipHorizontal(*img);
        output = &transformed;
    } else if (op == "flipVertical") {
        transformed = image::CropTool::FlipV(*img);
        output = &transformed;
    } else if (op == "straighten") {
        transformed = image::TransformTool::Straighten(*img, static_cast<float>(NumberAt(in, "degrees")));
        output = &transformed;
    } else {
        return Failure("unknown image operation: " + op);
    }

    if (!output->IsValid()) return Failure("image transform produced invalid output");
    if (!SaveImageOrFalse(*output, in)) return Failure("image encode failed: " + StringAt(in, "outputPath"));
    Json result = ImageMetadataJson(*output, desc);
    result["outputPath"] = StringAt(in, "outputPath");
    return Success(result);
}

Json InvokeGraph(const std::string& op, const Json& in) {
    using namespace XER::NodeGraph;
    if (op == "catalog") return Success(NodeTypeRegistry::Shared().ToJson());

    Graph graph;
    std::string error;
    if (!LoadGraphPayload(in, &graph, &error)) return Failure(error);
    if (op == "validate") {
        Json issues = Json::MakeArray();
        for (const auto& issue : graph.Validate()) {
            Json j = Json::MakeObject();
            j["severity"] = issue.severity == ValidationIssue::Severity::kError ? "error" : "warning";
            j["node"] = static_cast<uint64_t>(issue.node);
            j["message"] = issue.message;
            issues.Push(std::move(j));
        }
        return Success(issues);
    }
    if (op == "serialize") return Success(GraphToJson(graph));
    if (op == "run") {
        Executor executor(graph);
        if (in.Has("inputs") && in["inputs"].IsObject()) {
            for (const auto& [name, value] : in["inputs"].AsObject()) {
                executor.SetExternalInput(name, Value::FromJson(value));
            }
        }
        const ExecutionResult result = executor.Run();
        return Success(result.ToJson(executor));
    }
    return Failure("unknown graph operation: " + op);
}

Json InvokeAudio(const std::string& op, const Json& in) {
    using namespace XER::AndroidAudio;
    std::string error;
    if (op == "probe") {
        AudioProbeReport report;
        const std::string path = StringAt(in, "path");
        if (!AnalyzeAudioFile(path, &report, &error)) return Failure(error);
        return Success(FormatProbeReport(path, report));
    }
    if (op == "convert") {
        if (!ConvertAudioFile(StringAt(in, "inputPath"), StringAt(in, "outputPath"), &error)) return Failure(error);
        return Success(true);
    }
    if (op == "applyFx") {
        if (!ApplyEffectChainToFile(StringAt(in, "inputPath"), StringAt(in, "outputPath"), StringAt(in, "chainSpec"), &error)) return Failure(error);
        return Success(true);
    }
    if (op == "supportedEffects") return Success(StringsToJson(XerEffectChain::SupportedEffects()));
    if (op == "spatialRender") {
        if (!ApplySpatialPanoramaToFile(StringAt(in, "inputPath"), StringAt(in, "outputPath"),
                                        static_cast<float>(NumberAt(in, "azimuth")),
                                        static_cast<float>(NumberAt(in, "elevation")),
                                        static_cast<float>(NumberAt(in, "distance", 1.0)),
                                        StringAt(in, "mode"), &error)) return Failure(error);
        return Success(true);
    }
    if (op == "voiceTransform") {
        if (!ApplyVoiceTransformToFile(StringAt(in, "inputPath"), StringAt(in, "outputPath"), StringAt(in, "preset"), &error)) return Failure(error);
        return Success(true);
    }
    if (op == "playerLoad") {
        if (!SharedAudioPlayer().Load(StringAt(in, "path"), &error)) return Failure(error);
        return Success(true);
    }
    if (op == "playerStart") {
        if (!SharedAudioPlayer().Start(&error)) return Failure(error);
        return Success(true);
    }
    if (op == "playerResume") {
        if (!SharedAudioPlayer().Resume(&error)) return Failure(error);
        return Success(true);
    }
    if (op == "playerStop") {
        SharedAudioPlayer().Stop();
        return Success(true);
    }
    if (op == "playerPause") return Success(SharedAudioPlayer().Pause());
    if (op == "playerSeek") return Success(SharedAudioPlayer().Seek(NumberAt(in, "seconds")));
    if (op == "playerIsPlaying") return Success(SharedAudioPlayer().IsPlaying());
    if (op == "playerIsLoaded") return Success(SharedAudioPlayer().IsLoaded());
    if (op == "playerPosition") return Success(SharedAudioPlayer().PositionSeconds());
    if (op == "playerDuration") return Success(SharedAudioPlayer().DurationSeconds());
    if (op == "playerDescribe") return Success(SharedAudioPlayer().Describe());
    if (op == "playerSetVolume") {
        SharedAudioPlayer().SetVolume(static_cast<float>(NumberAt(in, "volume", 1.0)));
        return Success(true);
    }
    if (op == "playerSetLooping") {
        SharedAudioPlayer().SetLooping(BoolAt(in, "looping"));
        return Success(true);
    }
    if (op == "playerSetEffectEnabled") {
        return Success(SharedAudioPlayer().SetEffectEnabled(StringAt(in, "effect"), BoolAt(in, "enabled", true)));
    }
    if (op == "playerSetEffectParameter") {
        return Success(SharedAudioPlayer().SetEffectParameter(StringAt(in, "effect"), StringAt(in, "parameter"), static_cast<float>(NumberAt(in, "value"))));
    }
    return Failure("unknown audio operation: " + op);
}

void AddModule(Json* modules, const std::string& name, const std::string& status,
               std::initializer_list<const char*> operations) {
    Json module = Json::MakeObject();
    module["name"] = name;
    module["status"] = status;
    Json ops = Json::MakeArray();
    for (const char* op : operations) ops.Push(op);
    module["operations"] = ops;
    modules->Push(std::move(module));
}

std::string CatalogJson() {
    Json root = Json::MakeObject();
    root["api"] = "xer.native.extended";
    root["version"] = 1;
    root["implementation"] = "XER src JNI bridge";
    Json dependencies = Json::MakeObject();
    dependencies["absl"] = true;
    dependencies["range-v3"] = true;
    dependencies["icu"] = true;
    dependencies["ffmpeg"] = true;
    dependencies["skia"] = true;
    dependencies["cuda"] = false;
    root["dependencies"] = dependencies;

    Json modules = Json::MakeArray();
    AddModule(&modules, "core", "available", {"catalog", "invoke"});
    AddModule(&modules, "text", "available", {"normalize", "trim", "lower", "upper", "canonicalToken", "default", "keyValueLine", "isBlank", "equalsIgnoreCase", "startsWith", "endsWith", "split", "splitLines", "join", "replaceAll"});
    AddModule(&modules, "encoding", "available", {"hexEncode", "hexDecode", "hexDump", "base64Encode", "base64Decode"});
    AddModule(&modules, "files", "available", {"exists", "isFile", "isDirectory", "size", "readText", "writeText", "appendText", "readBase64", "writeBase64", "delete", "mkdirs", "list", "copy", "rename"});
    AddModule(&modules, "network", "available", {"request", "get", "post", "head"});
    AddModule(&modules, "sql", "available", {"execute", "query"});
    AddModule(&modules, "tz", "available", {"packDir", "write", "verify", "list", "readEntry"});
    AddModule(&modules, "cache", "available", {"root", "path", "exists", "remove", "writeText", "readText", "writeBase64", "readBase64"});
    AddModule(&modules, "buffer", "available", {"hexEncode", "concat", "slice", "indexOf", "lastIndexOf", "compare", "equals", "swap16", "swap32", "swap64", "utf8"});
    AddModule(&modules, "terminal", "available", {"write", "writeLine", "flush", "reset", "snapshot", "snapshotPlainText"});
    AddModule(&modules, "compression", "available", {"compressText", "decompressText"});
    AddModule(&modules, "diff", "available", {"text"});
    AddModule(&modules, "passwords", "available", {"generate", "strength", "presets"});
    AddModule(&modules, "archive", "available", {"create", "probe", "list", "extract", "readEntry", "addFiles", "removeEntries"});
    AddModule(&modules, "graph", "available", {"catalog", "validate", "serialize", "run"});
    AddModule(&modules, "audio", "available", {"probe", "convert", "applyFx", "supportedEffects", "spatialRender", "voiceTransform", "playerLoad", "playerStart", "playerStop", "playerPause", "playerResume", "playerSeek", "playerIsPlaying", "playerIsLoaded", "playerPosition", "playerDuration", "playerDescribe", "playerSetVolume", "playerSetLooping", "playerSetEffectEnabled", "playerSetEffectParameter"});
    AddModule(&modules, "media", "available", {"summary", "configuration", "license", "inputFormats", "outputFormats", "bitstreamFilters", "protocols", "codecs", "filters", "probe", "readPackets", "decodeVideo", "decodeAudio", "remux", "transcode", "filterGraph", "extractStream", "imageToJpeg"});
    AddModule(&modules, "image", "available", {"probe", "convert", "resize", "resizeNearest", "fit", "crop", "rotate90", "rotate180", "rotate270", "flipHorizontal", "flipVertical", "straighten"});
    AddModule(&modules, "skia", "available", {"summary", "version", "available", "capabilities", "parseColor", "colorToHex", "decodeFile", "encodePngFile", "encodeJpegFile", "scale", "crop", "flipHorizontal", "flipVertical", "rotate", "composite", "adjustBrightnessContrast", "adjustHsl", "adjustExposure"});
    AddModule(&modules, "ui", "unavailable-android", {"capabilityProbe"});
    AddModule(&modules, "v8", "unavailable-android", {"capabilityProbe"});
    root["modules"] = modules;
    root["nodeGraph"] = XER::NodeGraph::NodeTypeRegistry::Shared().ToJson();
    return root.Dump();
}

std::string InvokeJson(const std::string& module, const std::string& operation, const std::string& payload) {
    Json input;
    std::string parse_error;
    if (payload.empty()) {
        input = Json::MakeObject();
    } else if (!Json::Parse(payload, &input, &parse_error)) {
        return Failure("invalid JSON payload: " + parse_error).Dump();
    }
    if (!input.IsObject()) input = EmptyJsonObject();

    Json result;
    if (module == "text") result = InvokeText(operation, input);
    else if (module == "encoding") result = InvokeEncoding(operation, input);
    else if (module == "files") result = InvokeFiles(operation, input);
    else if (module == "network") result = InvokeNetwork(operation, input);
    else if (module == "sql") result = InvokeSql(operation, input);
    else if (module == "tz") result = InvokeTz(operation, input);
    else if (module == "cache") result = InvokeCache(operation, input);
    else if (module == "buffer") result = InvokeBuffer(operation, input);
    else if (module == "terminal") result = InvokeTerminal(operation, input);
    else if (module == "compression") result = InvokeCompression(operation, input);
    else if (module == "diff") result = InvokeDiff(operation, input);
    else if (module == "passwords") result = InvokePasswordsWithInput(operation, input);
    else if (module == "archive") result = InvokeArchive(operation, input);
    else if (module == "graph") result = InvokeGraph(operation, input);
    else if (module == "image") result = InvokeImage(operation, input);
    else if (module == "audio") result = InvokeAudio(operation, input);
    else if (module == "media") result = InvokeMedia(operation, input);
    else if (module == "skia") result = InvokeSkia(operation, input);
    else if (module == "core" && operation == "catalog") result = Success(CatalogJson());
    else result = Failure("unknown module or operation: " + module + "." + operation);
    return result.Dump();
}

}  // namespace

extern "C" JNIEXPORT jstring JNICALL
Java_com_xer_nativesdk_XerNative_catalog(JNIEnv* env, jclass) {
    return ToJString(env, CatalogJson());
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_xer_nativesdk_XerNative_invoke(JNIEnv* env, jclass, jstring module, jstring operation, jstring payload) {
    return ToJString(env, InvokeJson(ToStdString(env, module), ToStdString(env, operation), ToStdString(env, payload)));
}
