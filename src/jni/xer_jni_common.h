#pragma once

#include <jni.h>

#include "node_graph/node_graph_json.h"

#include <cstdint>
#include <string>
#include <vector>

namespace XER::Jni {

using XER::NodeGraph::Json;

std::string ToStdString(JNIEnv* env, jstring value);
jstring ToJString(JNIEnv* env, const std::string& value);

const Json& EmptyJsonObject();
std::string StringAt(const Json& json, const std::string& key, std::string fallback = {});
double NumberAt(const Json& json, const std::string& key, double fallback = 0.0);
bool BoolAt(const Json& json, const std::string& key, bool fallback = false);

Json Success(Json result = Json::MakeObject());
Json Failure(const std::string& error);
Json StringsToJson(const std::vector<std::string>& values);
std::vector<std::string> StringsFromJson(const Json& json);

std::string BytesToBase64(const std::vector<std::uint8_t>& data);
bool DecodeBase64Bytes(const Json& in, const std::string& key,
                       std::vector<std::uint8_t>* out, std::string* error);
Json BytesToJson(const std::string& data);

bool ReadFileBytes(const std::string& path, std::string* data, std::string* error);
bool WriteFileBytes(const std::string& path, const std::string& data, bool append, std::string* error);

}  // namespace XER::Jni
