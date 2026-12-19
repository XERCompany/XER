#pragma once

#include <cstddef>
#include <map>
#include <string>
#include <vector>

namespace XER::Jni::V8Runtime {

bool Available();
std::string Version();
bool Initialize(std::string* error);

// Evaluates arbitrary JavaScript. `result_json` is the JSON serialization of
// the completion value, or "null" for undefined/non-serializable values.
bool Evaluate(const std::string& source, const std::string& script_name,
              std::string* result_json, std::string* error);

// XER effect-script API compatible with tools/ServerAudio:
// REGISTER_EFFECT({id,name,parameters,process(buffer,parameters)}).
bool LoadEffectScript(const std::string& name_hint, const std::string& source,
                      std::vector<std::string>* ids, std::string* error);
bool HasEffect(const std::string& id);
std::vector<std::string> ListEffectIds();

struct EffectMeta {
    std::string id;
    std::string name;
    std::map<std::string, float> params;
};

bool GetEffectMeta(const std::string& id, EffectMeta* out);
bool RunEffect(const std::string& id, float* samples, size_t count,
               int channels, int sample_rate,
               const std::map<std::string, float>& overrides,
               std::string* error);

}  // namespace XER::Jni::V8Runtime
