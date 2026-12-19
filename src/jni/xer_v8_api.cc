#include "xer_audio_file.h"
#include "xer_v8_runtime.h"

#include "xer_jni_common.h"

namespace XER::Jni {
namespace {

Json EffectMetaJson(const V8Runtime::EffectMeta& meta) {
    Json item = Json::MakeObject();
    item["id"] = meta.id;
    item["name"] = meta.name;
    Json params = Json::MakeObject();
    for (const auto& [name, fallback] : meta.params) params[name] = fallback;
    item["parameters"] = params;
    return item;
}

bool LoadScriptInput(const Json& in, std::string* name, std::string* source, std::string* error) {
    *name = StringAt(in, "name", "effect.js");
    *source = StringAt(in, "source");
    if (!source->empty()) return true;
    const std::string path = StringAt(in, "path");
    if (path.empty()) {
        *error = "loadScript requires source or path";
        return false;
    }
    if (!ReadFileBytes(path, source, error)) return false;
    if (name->empty() || *name == "effect.js") {
        const size_t slash = path.find_last_of('/');
        *name = slash == std::string::npos ? path : path.substr(slash + 1);
    }
    return true;
}

}  // namespace

Json InvokeV8(const std::string& op, const Json& in) {
    std::string error;
    if (op == "capabilityProbe" || op == "available") {
        Json result = Json::MakeObject();
        result["available"] = V8Runtime::Available();
        result["engine"] = "v8";
        result["version"] = V8Runtime::Version();
        result["scriptApi"] = "REGISTER_EFFECT";
        result["nativeBridge"] = "XER.invoke";
        return Success(result);
    }
    if (op == "initialize") {
        if (!V8Runtime::Initialize(&error)) return Failure(error);
        return Success(true);
    }
    if (op == "eval") {
        std::string result_json;
        if (!V8Runtime::Evaluate(StringAt(in, "source"), StringAt(in, "name", "eval.js"),
                                 &result_json, &error)) {
            return Failure(error);
        }
        Json parsed;
        std::string parse_error;
        if (Json::Parse(result_json, &parsed, &parse_error)) return Success(parsed);
        return Success(result_json);
    }
    if (op == "loadScript") {
        std::string name;
        std::string source;
        if (!LoadScriptInput(in, &name, &source, &error)) return Failure(error);
        std::vector<std::string> ids;
        if (!V8Runtime::LoadEffectScript(name, source, &ids, &error)) return Failure(error);
        return Success(StringsToJson(ids));
    }
    if (op == "listEffects") {
        Json list = Json::MakeArray();
        for (const std::string& id : V8Runtime::ListEffectIds()) {
            V8Runtime::EffectMeta meta;
            if (V8Runtime::GetEffectMeta(id, &meta)) list.Push(EffectMetaJson(meta));
        }
        return Success(list);
    }
    if (op == "effectMeta") {
        V8Runtime::EffectMeta meta;
        if (!V8Runtime::GetEffectMeta(StringAt(in, "id"), &meta)) {
            return Failure("unknown script effect: " + StringAt(in, "id"));
        }
        return Success(EffectMetaJson(meta));
    }
    if (op == "renderEffect") {
        AndroidAudio::AudioBuffer audio;
        if (!AndroidAudio::LoadAudioFile(StringAt(in, "inputPath"), &audio, &error)) return Failure(error);
        std::map<std::string, float> parameters;
        if (in.Has("parameters") && in["parameters"].IsObject()) {
            for (const auto& [key, value] : in["parameters"].AsObject()) {
                parameters[key] = static_cast<float>(value.AsNumber());
            }
        }
        if (!V8Runtime::RunEffect(StringAt(in, "id"), audio.samples.data(), audio.samples.size(),
                                  audio.channels, audio.sample_rate, parameters, &error)) {
            return Failure(error);
        }
        if (!AndroidAudio::SaveAudioFile(StringAt(in, "outputPath"), audio, &error)) return Failure(error);
        Json result = Json::MakeObject();
        result["frames"] = static_cast<int64_t>(audio.FrameCount());
        result["channels"] = audio.channels;
        result["sampleRate"] = audio.sample_rate;
        return Success(result);
    }
    return Failure("unknown v8 operation: " + op);
}

}  // namespace XER::Jni
