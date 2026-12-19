#include "xer_jni_common.h"

#include <absl/strings/escaping.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <system_error>
#include <utility>

namespace XER::Jni {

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

std::string StringAt(const Json& json, const std::string& key, std::string fallback) {
    return json.IsObject() && json.Has(key) && json[key].IsString() ? json[key].AsString() : fallback;
}

double NumberAt(const Json& json, const std::string& key, double fallback) {
    return json.IsObject() && json.Has(key) ? json[key].AsNumber(fallback) : fallback;
}

bool BoolAt(const Json& json, const std::string& key, bool fallback) {
    return json.IsObject() && json.Has(key) ? json[key].AsBool(fallback) : fallback;
}

Json Success(Json result) {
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

}  // namespace XER::Jni
