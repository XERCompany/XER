#include "sql/storage/sqlite_database.h"
#include <absl/strings/escaping.h>
#include <cstdint>
#include <variant>
#include <vector>

#include "xer_jni_common.h"

namespace XER::Jni {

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

}  // namespace XER::Jni
