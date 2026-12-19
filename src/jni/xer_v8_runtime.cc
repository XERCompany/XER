#include "xer_v8_runtime.h"

#include <libplatform/libplatform.h>
#include <v8.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>
#include <utility>

#include "xer_jni_modules.h"

namespace XER::Jni::V8Runtime {
namespace {

struct JsEffect {
    std::string id;
    std::string name;
    std::map<std::string, float> params;
    v8::Global<v8::Object> spec;
};

struct Engine {
    std::unique_ptr<v8::Platform> platform;
    std::unique_ptr<v8::ArrayBuffer::Allocator> allocator;
    v8::Isolate* isolate = nullptr;
    v8::Global<v8::Context> context;
    std::map<std::string, JsEffect> effects;
    std::vector<std::string> pending_ids;
    bool started = false;
};

std::mutex g_mutex;
Engine g_engine;
bool g_init_tried = false;
std::string g_init_error;

std::string ToStd(v8::Isolate* isolate, v8::Local<v8::Value> value) {
    v8::String::Utf8Value text(isolate, value);
    return *text ? *text : std::string();
}

std::string DescribeException(v8::Isolate* isolate, v8::TryCatch& try_catch) {
    v8::Local<v8::Value> stack_value;
    if (try_catch.StackTrace(isolate->GetCurrentContext()).ToLocal(&stack_value)) {
        v8::String::Utf8Value stack(isolate, stack_value);
        if (stack.length() > 0) return *stack;
    }
    v8::String::Utf8Value exception(isolate, try_catch.Exception());
    if (exception.length() > 0) return *exception;
    return "unknown JavaScript exception";
}

bool JsonStringify(v8::Isolate* isolate, v8::Local<v8::Context> context,
                   v8::Local<v8::Value> value, std::string* out, std::string* error) {
    if (value.IsEmpty() || value->IsUndefined()) {
        *out = "null";
        return true;
    }
    v8::TryCatch try_catch(isolate);
    v8::Local<v8::String> json;
    if (!v8::JSON::Stringify(context, value).ToLocal(&json)) {
        if (try_catch.HasCaught()) {
            *error = DescribeException(isolate, try_catch);
        } else {
            *error = "JavaScript result is not JSON-serializable";
        }
        return false;
    }
    *out = ToStd(isolate, json);
    return true;
}

void NativeInvoke(const v8::FunctionCallbackInfo<v8::Value>& info) {
    v8::Isolate* isolate = info.GetIsolate();
    v8::HandleScope scope(isolate);
    v8::Local<v8::Context> context = isolate->GetCurrentContext();
    if (info.Length() < 2) {
        isolate->ThrowException(v8::String::NewFromUtf8Literal(
            isolate, "XER.invoke(module, operation[, payload]) expects at least two arguments"));
        return;
    }
    const std::string module = ToStd(isolate, info[0]);
    const std::string operation = ToStd(isolate, info[1]);
    if (module == "v8") {
        isolate->ThrowException(v8::String::NewFromUtf8Literal(
            isolate, "recursive XER.invoke('v8', ...) calls are not allowed"));
        return;
    }

    std::string payload = "{}";
    if (info.Length() >= 3 && !info[2]->IsUndefined()) {
        if (info[2]->IsString()) {
            payload = ToStd(isolate, info[2]);
        } else {
            std::string stringify_error;
            if (!JsonStringify(isolate, context, info[2], &payload, &stringify_error)) {
                isolate->ThrowException(v8::String::NewFromUtf8(
                    isolate, stringify_error.c_str()).ToLocalChecked());
                return;
            }
        }
    }

    const std::string response = XER::Jni::InvokeJson(module, operation, payload);
    v8::Local<v8::String> response_text;
    if (!v8::String::NewFromUtf8(isolate, response.data(), v8::NewStringType::kNormal,
                                 static_cast<int>(response.size())).ToLocal(&response_text)) {
        isolate->ThrowException(v8::String::NewFromUtf8Literal(isolate, "XER response allocation failed"));
        return;
    }
    v8::Local<v8::Value> parsed;
    if (v8::JSON::Parse(context, response_text).ToLocal(&parsed)) {
        info.GetReturnValue().Set(parsed);
    } else {
        info.GetReturnValue().Set(response_text);
    }
}

void RegisterEffect(const v8::FunctionCallbackInfo<v8::Value>& info) {
    v8::Isolate* isolate = info.GetIsolate();
    v8::HandleScope scope(isolate);
    if (info.Length() < 1 || !info[0]->IsObject()) {
        isolate->ThrowException(v8::String::NewFromUtf8Literal(
            isolate, "REGISTER_EFFECT expects a spec object"));
        return;
    }
    v8::Local<v8::Object> spec = info[0].As<v8::Object>();
    v8::Local<v8::Context> context = isolate->GetCurrentContext();

    JsEffect effect;
    auto get_string = [&](const char* key) -> std::string {
        v8::Local<v8::Value> value;
        if (!spec->Get(context, v8::String::NewFromUtf8(isolate, key).ToLocalChecked()).ToLocal(&value) ||
            !value->IsString()) {
            return {};
        }
        return ToStd(isolate, value);
    };
    effect.id = get_string("id");
    effect.name = get_string("name");
    if (effect.id.empty()) effect.id = effect.name;
    if (effect.name.empty()) effect.name = effect.id;
    if (effect.id.empty()) {
        isolate->ThrowException(v8::String::NewFromUtf8Literal(
            isolate, "REGISTER_EFFECT: spec needs 'id' or 'name'"));
        return;
    }

    v8::Local<v8::Value> parameters_value;
    if (spec->Get(context, v8::String::NewFromUtf8Literal(isolate, "parameters"))
            .ToLocal(&parameters_value) && parameters_value->IsArray()) {
        v8::Local<v8::Array> array = parameters_value.As<v8::Array>();
        for (uint32_t index = 0; index < array->Length(); ++index) {
            v8::Local<v8::Value> element;
            if (!array->Get(context, index).ToLocal(&element)) continue;
            if (element->IsString()) {
                effect.params[ToStd(isolate, element)] = 0.0f;
            } else if (element->IsObject()) {
                v8::Local<v8::Object> object = element.As<v8::Object>();
                v8::Local<v8::Value> name_value;
                v8::Local<v8::Value> default_value;
                if (object->Get(context, v8::String::NewFromUtf8Literal(isolate, "name"))
                        .ToLocal(&name_value) && name_value->IsString()) {
                    float fallback = 0.0f;
                    if (object->Get(context, v8::String::NewFromUtf8Literal(isolate, "default"))
                            .ToLocal(&default_value) && default_value->IsNumber()) {
                        fallback = static_cast<float>(default_value->NumberValue(context).FromJust());
                    }
                    effect.params[ToStd(isolate, name_value)] = fallback;
                }
            }
        }
    }

    v8::Local<v8::Value> process;
    if (!spec->Get(context, v8::String::NewFromUtf8Literal(isolate, "process"))
             .ToLocal(&process) || !process->IsFunction()) {
        isolate->ThrowException(v8::String::NewFromUtf8Literal(
            isolate, "REGISTER_EFFECT: spec has no process() function"));
        return;
    }

    effect.spec.Reset(isolate, spec);
    const std::string id = effect.id;
    auto existing = g_engine.effects.find(id);
    if (existing != g_engine.effects.end()) {
        existing->second = std::move(effect);
    } else {
        existing = g_engine.effects.emplace(id, std::move(effect)).first;
    }
    g_engine.pending_ids.push_back(existing->first);
}

const char kBufferShim[] = R"JS(
function __xer_make_buffer(f32, channels, sampleRate) {
    return {
        _a: f32,
        get length() { return this._a.length; },
        channels: channels,
        sampleRate: sampleRate,
        readSample(i) { return this._a[i]; },
        writeSample(i, v) { this._a[i] = v; },
        read(ch, frame) { return this._a[frame * this.channels + ch]; },
        write(ch, frame, v) { this._a[frame * this.channels + ch] = v; },
        lerp(a, b, t) { if (t === undefined) t = 0.5; return a + (b - a) * t; },
        mergeApplyFromIndex(i, v) { this._a[i] += v; },
        fill(v) { this._a.fill(v); },
        getChannelData(ch) {
            const n = Math.floor(this._a.length / this.channels);
            const out = new Float32Array(n);
            for (let f = 0; f < n; f++) out[f] = this._a[f * this.channels + ch];
            return out;
        },
        toArray() { return Array.from(this._a); }
    };
}
)JS";

bool EvalUnlocked(const std::string& source, const std::string& name,
                  v8::Local<v8::Value>* result_out, std::string* error) {
    v8::Isolate* isolate = g_engine.isolate;
    v8::Isolate::Scope isolate_scope(isolate);
    v8::HandleScope handle_scope(isolate);
    v8::Local<v8::Context> context = v8::Local<v8::Context>::New(isolate, g_engine.context);
    v8::Context::Scope context_scope(context);
    v8::TryCatch try_catch(isolate);

    v8::Local<v8::String> source_text;
    if (!v8::String::NewFromUtf8(isolate, source.data(), v8::NewStringType::kNormal,
                                 static_cast<int>(source.size())).ToLocal(&source_text)) {
        *error = "v8: out of memory building source";
        return false;
    }
    v8::ScriptOrigin origin(v8::String::NewFromUtf8(isolate, name.c_str()).ToLocalChecked());
    v8::Local<v8::Script> script;
    if (!v8::Script::Compile(context, source_text, &origin).ToLocal(&script)) {
        *error = "js compile: " + DescribeException(isolate, try_catch);
        return false;
    }
    v8::Local<v8::Value> result;
    if (!script->Run(context).ToLocal(&result)) {
        *error = "js run: " + DescribeException(isolate, try_catch);
        return false;
    }
    if (result_out != nullptr) {
        *result_out = result;
    }
    return true;
}

bool InitializeUnlocked(std::string* error) {
    if (g_engine.started) return true;
    if (g_init_tried) {
        *error = g_init_error;
        return false;
    }
    g_init_tried = true;

    v8::V8::InitializeICUDefaultLocation(nullptr);
    v8::V8::InitializeExternalStartupData(nullptr);
    g_engine.platform = v8::platform::NewDefaultPlatform();
    v8::V8::InitializePlatform(g_engine.platform.get());
    v8::V8::Initialize();

    v8::Isolate::CreateParams params;
    g_engine.allocator.reset(v8::ArrayBuffer::Allocator::NewDefaultAllocator());
    params.array_buffer_allocator = g_engine.allocator.get();
    g_engine.isolate = v8::Isolate::New(params);
    if (g_engine.isolate == nullptr) {
        g_init_error = "v8: isolate allocation failed";
        *error = g_init_error;
        return false;
    }

    {
        v8::Isolate::Scope isolate_scope(g_engine.isolate);
        v8::HandleScope handle_scope(g_engine.isolate);
        v8::Local<v8::ObjectTemplate> global = v8::ObjectTemplate::New(g_engine.isolate);
        global->Set(v8::String::NewFromUtf8Literal(g_engine.isolate, "REGISTER_EFFECT"),
                    v8::FunctionTemplate::New(g_engine.isolate, RegisterEffect));
        v8::Local<v8::Context> context = v8::Context::New(g_engine.isolate, nullptr, global);
        v8::Context::Scope context_scope(context);

        v8::Local<v8::Object> xer = v8::Object::New(g_engine.isolate);
        v8::Local<v8::Function> invoke;
        if (!v8::Function::New(context, NativeInvoke).ToLocal(&invoke)) {
            g_init_error = "v8: cannot create XER.invoke";
            *error = g_init_error;
            return false;
        }
        xer->Set(context, v8::String::NewFromUtf8Literal(g_engine.isolate, "invoke"), invoke).Check();
        xer->Set(context, v8::String::NewFromUtf8Literal(g_engine.isolate, "engine"),
                 v8::String::NewFromUtf8Literal(g_engine.isolate, "v8")).Check();
        context->Global()->Set(context, v8::String::NewFromUtf8Literal(g_engine.isolate, "XER"), xer).Check();
        context->Global()->Set(context, v8::String::NewFromUtf8Literal(g_engine.isolate, "xerInvoke"), invoke).Check();
        g_engine.context.Reset(g_engine.isolate, context);
    }

    if (!EvalUnlocked(kBufferShim, "xer_buffer_shim.js", nullptr, &g_init_error)) {
        *error = g_init_error;
        return false;
    }
    g_engine.started = true;
    return true;
}

}  // namespace

bool Available() { return true; }

std::string Version() { return v8::V8::GetVersion(); }

bool Initialize(std::string* error) {
    std::lock_guard<std::mutex> lock(g_mutex);
    return InitializeUnlocked(error);
}

bool Evaluate(const std::string& source, const std::string& script_name,
              std::string* result_json, std::string* error) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!InitializeUnlocked(error)) return false;
    v8::Isolate* isolate = g_engine.isolate;
    v8::HandleScope handle_scope(isolate);
    v8::Local<v8::Value> result;
    if (!EvalUnlocked(source, script_name, &result, error)) return false;
    v8::Local<v8::Context> context = v8::Local<v8::Context>::New(isolate, g_engine.context);
    return JsonStringify(isolate, context, result, result_json, error);
}

bool LoadEffectScript(const std::string& name_hint, const std::string& source,
                      std::vector<std::string>* ids, std::string* error) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!InitializeUnlocked(error)) return false;
    g_engine.pending_ids.clear();
    if (!EvalUnlocked(source, name_hint, nullptr, error)) return false;
    if (ids != nullptr) *ids = g_engine.pending_ids;
    g_engine.pending_ids.clear();
    if (ids != nullptr && ids->empty()) {
        *error = "script registered no effects (missing REGISTER_EFFECT)";
        return false;
    }
    return true;
}

bool HasEffect(const std::string& id) {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_engine.effects.find(id) != g_engine.effects.end();
}

std::vector<std::string> ListEffectIds() {
    std::lock_guard<std::mutex> lock(g_mutex);
    std::vector<std::string> ids;
    ids.reserve(g_engine.effects.size());
    for (const auto& [id, effect] : g_engine.effects) ids.push_back(id);
    return ids;
}

bool GetEffectMeta(const std::string& id, EffectMeta* out) {
    std::lock_guard<std::mutex> lock(g_mutex);
    const auto it = g_engine.effects.find(id);
    if (it == g_engine.effects.end() || out == nullptr) return false;
    out->id = it->second.id;
    out->name = it->second.name;
    out->params = it->second.params;
    return true;
}

bool RunEffect(const std::string& id, float* samples, size_t count,
               int channels, int sample_rate,
               const std::map<std::string, float>& overrides,
               std::string* error) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!InitializeUnlocked(error)) return false;
    const auto it = g_engine.effects.find(id);
    if (it == g_engine.effects.end()) {
        *error = "unknown script effect " + id;
        return false;
    }
    if (samples == nullptr || count == 0 || channels <= 0 || sample_rate <= 0) {
        *error = "invalid audio buffer";
        return false;
    }

    v8::Isolate* isolate = g_engine.isolate;
    v8::Isolate::Scope isolate_scope(isolate);
    v8::HandleScope handle_scope(isolate);
    v8::Local<v8::Context> context = v8::Local<v8::Context>::New(isolate, g_engine.context);
    v8::Context::Scope context_scope(context);
    v8::TryCatch try_catch(isolate);

    v8::Local<v8::Object> params_object = v8::Object::New(isolate);
    std::map<std::string, float> merged = it->second.params;
    for (const auto& [key, value] : overrides) merged[key] = value;
    for (const auto& [key, value] : merged) {
        params_object->Set(context,
                           v8::String::NewFromUtf8(isolate, key.c_str()).ToLocalChecked(),
                           v8::Number::New(isolate, value)).Check();
    }

    const size_t bytes = count * sizeof(float);
    std::unique_ptr<v8::BackingStore> store = v8::ArrayBuffer::NewBackingStore(isolate, bytes);
    if (!store) {
        *error = "v8: backing store allocation failed";
        return false;
    }
    std::memcpy(store->Data(), samples, bytes);
    v8::Local<v8::ArrayBuffer> array_buffer = v8::ArrayBuffer::New(isolate, std::move(store));
    v8::Local<v8::Value> constructor_args[] = {array_buffer};
    v8::Local<v8::Value> constructor_value;
    if (!context->Global()->Get(context, v8::String::NewFromUtf8Literal(isolate, "Float32Array"))
             .ToLocal(&constructor_value) || !constructor_value->IsFunction()) {
        *error = "v8: no Float32Array constructor";
        return false;
    }
    v8::Local<v8::Object> f32;
    if (!v8::Local<v8::Function>::Cast(constructor_value)
             ->NewInstance(context, 1, constructor_args).ToLocal(&f32)) {
        *error = "v8: Float32Array construction failed";
        return false;
    }

    v8::Local<v8::Value> make_buffer;
    if (!context->Global()->Get(context, v8::String::NewFromUtf8Literal(isolate, "__xer_make_buffer"))
             .ToLocal(&make_buffer) || !make_buffer->IsFunction()) {
        *error = "v8: buffer shim missing";
        return false;
    }
    v8::Local<v8::Value> make_args[] = {
        f32, v8::Int32::New(isolate, channels), v8::Int32::New(isolate, sample_rate)};
    v8::Local<v8::Value> buffer;
    if (!v8::Local<v8::Function>::Cast(make_buffer)
             ->Call(context, context->Global(), 3, make_args).ToLocal(&buffer)) {
        *error = "v8: " + DescribeException(isolate, try_catch);
        return false;
    }

    v8::Local<v8::Object> spec = v8::Local<v8::Object>::New(isolate, it->second.spec);
    v8::Local<v8::Value> process_value;
    if (!spec->Get(context, v8::String::NewFromUtf8Literal(isolate, "process"))
             .ToLocal(&process_value) || !process_value->IsFunction()) {
        *error = "script " + id + " lost its process()";
        return false;
    }
    v8::Local<v8::Value> call_args[] = {buffer, params_object};
    v8::Local<v8::Value> result;
    if (!v8::Local<v8::Function>::Cast(process_value)
             ->Call(context, spec, 2, call_args).ToLocal(&result)) {
        *error = "process() threw: " + DescribeException(isolate, try_catch);
        return false;
    }

    v8::Local<v8::Value> array_value;
    if (!v8::Local<v8::Object>::Cast(buffer)
             ->Get(context, v8::String::NewFromUtf8Literal(isolate, "_a"))
             .ToLocal(&array_value) || !array_value->IsFloat32Array()) {
        *error = "buffer._a is not a Float32Array";
        return false;
    }
    v8::Local<v8::Float32Array> output = v8::Local<v8::Float32Array>::Cast(array_value);
    const size_t copy_count = std::min<size_t>(count, output->Length());
    std::shared_ptr<v8::BackingStore> output_store = output->Buffer()->GetBackingStore();
    std::memcpy(samples,
                static_cast<const char*>(output_store->Data()) + output->ByteOffset(),
                copy_count * sizeof(float));
    return true;
}

}  // namespace XER::Jni::V8Runtime
