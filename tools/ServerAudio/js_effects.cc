// ServerAudio JS effect engine — V8 backend.
// See js_effects.h for the script format and the buffer API contract.
//
// Threading: ServerAudio serves each client on its own thread; every entry
// point serializes on a single mutex — V8 isolates are not thread-safe.

#include "js_effects.h"

#if defined(XER_SERVERAUDIO_V8)

#include <libplatform/libplatform.h>
#include <v8.h>

#include <cmath>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace ServerAudioJs {
namespace {

struct JsEffect {
	std::string id;
	std::string name;
	std::map<std::string, float> params;
	v8::Global<v8::Object> spec;  // the REGISTER_EFFECT argument
};

struct Engine {
	std::unique_ptr<v8::Platform> platform;
	v8::Isolate* isolate = nullptr;
	v8::Global<v8::Context> context;
	std::map<std::string, JsEffect> effects;
	std::vector<std::string> pending_ids;  // ids registered during eval
	bool v8_started = false;
};

std::mutex g_mutex;
Engine g_engine;
bool g_init_tried = false;
std::string g_init_error;

std::string ToStd(v8::Isolate* isolate, v8::Local<v8::Value> v) {
	v8::String::Utf8Value s(isolate, v);
	return *s ? *s : std::string();
}

std::string DescribeException(v8::Isolate* isolate, v8::TryCatch& tc) {
	v8::String::Utf8Value ex(isolate, tc.Exception());
	v8::String::Utf8Value st(isolate, tc.StackTrace());
	if (st.length() > 0) return *st;
	if (ex.length() > 0) return *ex;
	return "unknown js exception";
}

// REGISTER_EFFECT({...}) — collects specs into the registry.
void RegisterEffect(const v8::FunctionCallbackInfo<v8::Value>& info) {
	v8::Isolate* isolate = info.GetIsolate();
	v8::HandleScope scope(isolate);
	if (info.Length() < 1 || !info[0]->IsObject()) {
		isolate->ThrowException(v8::String::NewFromUtf8Literal(
		    isolate, "REGISTER_EFFECT expects a spec object"));
		return;
	}
	v8::Local<v8::Object> spec = info[0].As<v8::Object>();
	v8::Local<v8::Context> ctx = isolate->GetCurrentContext();

	JsEffect effect;
	auto get_str = [&](const char* key) -> std::string {
		v8::Local<v8::Value> v;
		if (!spec->Get(ctx, v8::String::NewFromUtf8Literal(isolate, key))
		         .ToLocal(&v) ||
		    !v->IsString()) {
			return {};
		}
		return ToStd(isolate, v);
	};
	effect.id = get_str("id");
	effect.name = get_str("name");
	if (effect.id.empty()) effect.id = effect.name;
	if (effect.name.empty()) effect.name = effect.id;
	if (effect.id.empty()) {
		isolate->ThrowException(v8::String::NewFromUtf8Literal(
		    isolate, "REGISTER_EFFECT: spec needs 'id' or 'name'"));
		return;
	}

	// parameters: array of "name" strings or {name, default} objects.
	v8::Local<v8::Value> pv;
	if (spec->Get(ctx, v8::String::NewFromUtf8Literal(isolate, "parameters"))
	        .ToLocal(&pv) &&
	    pv->IsArray()) {
		v8::Local<v8::Array> arr = pv.As<v8::Array>();
		for (uint32_t i = 0; i < arr->Length(); ++i) {
			v8::Local<v8::Value> el;
			if (!arr->Get(ctx, i).ToLocal(&el)) continue;
			if (el->IsString()) {
				effect.params[ToStd(isolate, el)] = 0.0f;
			} else if (el->IsObject()) {
				v8::Local<v8::Object> o = el.As<v8::Object>();
				v8::Local<v8::Value> nv, dv;
				if (o->Get(ctx, v8::String::NewFromUtf8Literal(isolate, "name"))
				        .ToLocal(&nv) &&
				    nv->IsString()) {
					float def = 0.0f;
					if (o->Get(ctx, v8::String::NewFromUtf8Literal(
					              isolate, "default"))
					        .ToLocal(&dv) &&
					    dv->IsNumber()) {
						def = static_cast<float>(dv->NumberValue(ctx).FromJust());
					}
					effect.params[ToStd(isolate, nv)] = def;
				}
			}
		}
	}

	// `process` must be callable.
	v8::Local<v8::Value> proc;
	if (!spec->Get(ctx, v8::String::NewFromUtf8Literal(isolate, "process"))
	         .ToLocal(&proc) ||
	    !proc->IsFunction()) {
		isolate->ThrowException(v8::String::NewFromUtf8Literal(
		    isolate, "REGISTER_EFFECT: spec has no process() function"));
		return;
	}

	effect.spec.Reset(isolate, spec);
	g_engine.effects[effect.id] = std::move(effect);
	g_engine.pending_ids.push_back(
	    g_engine.effects.find(effect.id)->first);
}

// Buffer shim evaluated once inside the script context — keeps the C++ side
// free of v8::ObjectTemplate machinery.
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
                  std::string* error) {
	v8::Isolate* isolate = g_engine.isolate;
	v8::Isolate::Scope isolate_scope(isolate);
	v8::HandleScope handle_scope(isolate);
	v8::Local<v8::Context> ctx =
	    v8::Local<v8::Context>::New(isolate, g_engine.context);
	v8::Context::Scope context_scope(ctx);
	v8::TryCatch tc(isolate);

	v8::Local<v8::String> src;
	if (!v8::String::NewFromUtf8(isolate, source.data(),
	                             v8::NewStringType::kNormal,
	                             static_cast<int>(source.size()))
	         .ToLocal(&src)) {
		*error = "v8: out of memory building source";
		return false;
	}
	v8::ScriptOrigin origin(
	    v8::String::NewFromUtf8(isolate, name.c_str()).ToLocalChecked());
	v8::Local<v8::Script> script;
	if (!v8::Script::Compile(ctx, src, &origin).ToLocal(&script)) {
		*error = "js compile: " + DescribeException(isolate, tc);
		return false;
	}
	v8::Local<v8::Value> result;
	if (!script->Run(ctx).ToLocal(&result)) {
		*error = "js run: " + DescribeException(isolate, tc);
		return false;
	}
	return true;
}

}  // namespace

bool Available() { return true; }

bool Init(std::string* error) {
	std::lock_guard<std::mutex> lock(g_mutex);
	if (g_engine.v8_started) return true;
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
	params.array_buffer_allocator =
	    v8::ArrayBuffer::Allocator::NewDefaultAllocator();
	g_engine.isolate = v8::Isolate::New(params);

	{
		v8::Isolate::Scope isolate_scope(g_engine.isolate);
		v8::HandleScope handle_scope(g_engine.isolate);
		v8::Local<v8::ObjectTemplate> global = v8::ObjectTemplate::New(g_engine.isolate);
		global->Set(v8::String::NewFromUtf8Literal(g_engine.isolate, "REGISTER_EFFECT"),
		            v8::FunctionTemplate::New(g_engine.isolate, RegisterEffect));
		v8::Local<v8::Context> ctx =
		    v8::Context::New(g_engine.isolate, nullptr, global);
		g_engine.context.Reset(g_engine.isolate, ctx);
	}
	if (!EvalUnlocked(kBufferShim, "xer_buffer_shim.js", &g_init_error)) {
		return false;
	}
	g_engine.v8_started = true;
	return true;
}

bool LoadScript(const std::string& name_hint,
                const std::string& source,
                std::vector<std::string>* ids,
                std::string* error) {
	std::lock_guard<std::mutex> lock(g_mutex);
	if (!g_engine.v8_started) {
		*error = "js engine not initialized";
		return false;
	}
	g_engine.pending_ids.clear();
	if (!EvalUnlocked(source, name_hint, error)) return false;
	*ids = g_engine.pending_ids;
	g_engine.pending_ids.clear();
	if (ids->empty()) {
		*error = "script registered no effects (missing REGISTER_EFFECT)";
		return false;
	}
	return true;
}

bool HasEffect(const std::string& id) {
	std::lock_guard<std::mutex> lock(g_mutex);
	return g_engine.effects.find(id) != g_engine.effects.end();
}

std::vector<std::string> ListIds() {
	std::lock_guard<std::mutex> lock(g_mutex);
	std::vector<std::string> ids;
	for (const auto& [id, effect] : g_engine.effects) ids.push_back(id);
	return ids;
}

bool GetMeta(const std::string& id, EffectMeta* out) {
	std::lock_guard<std::mutex> lock(g_mutex);
	const auto it = g_engine.effects.find(id);
	if (it == g_engine.effects.end()) return false;
	out->id = it->second.id;
	out->name = it->second.name;
	out->params = it->second.params;
	return true;
}

bool Run(const std::string& id,
         float* samples, size_t count,
         int channels, int sample_rate,
         const std::map<std::string, float>& overrides,
         std::string* error) {
	std::lock_guard<std::mutex> lock(g_mutex);
	const auto it = g_engine.effects.find(id);
	if (it == g_engine.effects.end()) {
		*error = "unknown script effect " + id;
		return false;
	}
	v8::Isolate* isolate = g_engine.isolate;
	v8::Isolate::Scope isolate_scope(isolate);
	v8::HandleScope handle_scope(isolate);
	v8::Local<v8::Context> ctx =
	    v8::Local<v8::Context>::New(isolate, g_engine.context);
	v8::Context::Scope context_scope(ctx);
	v8::TryCatch tc(isolate);

	// parameters object: declared defaults + overrides.
	v8::Local<v8::Object> params_obj = v8::Object::New(isolate);
	std::map<std::string, float> merged = it->second.params;
	for (const auto& [k, v] : overrides) merged[k] = v;
	for (const auto& [k, v] : merged) {
		params_obj
		    ->Set(ctx, v8::String::NewFromUtf8(isolate, k.c_str()).ToLocalChecked(),
		          v8::Number::New(isolate, v))
		    .Check();
	}

	// Float32Array over a fresh backing store seeded with the samples.
	const size_t bytes = count * sizeof(float);
	std::unique_ptr<v8::BackingStore> store =
	    v8::ArrayBuffer::NewBackingStore(bytes);
	if (!store) {
		*error = "v8: backing store alloc failed";
		return false;
	}
	std::memcpy(store->Data(), samples, bytes);
	v8::Local<v8::ArrayBuffer> ab =
	    v8::ArrayBuffer::New(isolate, std::move(store));
	v8::Local<v8::Value> ctor_args[] = {ab};
	v8::Local<v8::Value> f32_ctor_v;
	if (!ctx->Global()
	         ->Get(ctx,
	               v8::String::NewFromUtf8Literal(isolate, "Float32Array"))
	         .ToLocal(&f32_ctor_v) ||
	    !f32_ctor_v->IsFunction()) {
		*error = "v8: no Float32Array constructor";
		return false;
	}
	v8::Local<v8::Object> f32;
	if (!v8::Local<v8::Function>::Cast(f32_ctor_v)
	         ->NewInstance(ctx, 1, ctor_args)
	         .ToLocal(&f32)) {
		*error = "v8: Float32Array construction failed";
		return false;
	}

	// buffer = __xer_make_buffer(f32, channels, sampleRate)
	v8::Local<v8::Value> mk;
	if (!ctx->Global()
	         ->Get(ctx, v8::String::NewFromUtf8Literal(
	                        isolate, "__xer_make_buffer"))
	         .ToLocal(&mk) ||
	    !mk->IsFunction()) {
		*error = "v8: buffer shim missing";
		return false;
	}
	v8::Local<v8::Value> mk_args[] = {
	    f32, v8::Int32::New(isolate, channels),
	    v8::Int32::New(isolate, sample_rate)};
	v8::Local<v8::Value> buffer;
	if (!v8::Local<v8::Function>::Cast(mk)
	         ->Call(ctx, ctx->Global(), 3, mk_args)
	         .ToLocal(&buffer)) {
		*error = "v8: " + DescribeException(isolate, tc);
		return false;
	}

	v8::Local<v8::Object> spec =
	    v8::Local<v8::Object>::New(isolate, it->second.spec);
	v8::Local<v8::Value> proc_v;
	if (!spec->Get(ctx, v8::String::NewFromUtf8Literal(isolate, "process"))
	         .ToLocal(&proc_v) ||
	    !proc_v->IsFunction()) {
		*error = "script " + id + " lost its process()";
		return false;
	}
	v8::Local<v8::Value> call_args[] = {buffer, params_obj};
	v8::Local<v8::Value> result;
	if (!v8::Local<v8::Function>::Cast(proc_v)
	         ->Call(ctx, spec, 2, call_args)
	         .ToLocal(&result)) {
		*error = "process() threw: " + DescribeException(isolate, tc);
		return false;
	}
	if (result.IsEmpty()) {
		*error = "process() returned nothing";
		return false;
	}

	// read the Float32Array contents back
	{
		v8::Local<v8::Value> a_v;
		if (!v8::Local<v8::Object>::Cast(buffer)
		         ->Get(ctx, v8::String::NewFromUtf8Literal(isolate, "_a"))
		         .ToLocal(&a_v) ||
		    !a_v->IsFloat32Array()) {
			*error = "buffer._a is not a Float32Array";
			return false;
		}
		v8::Local<v8::Float32Array> f32_out =
		    v8::Local<v8::Float32Array>::Cast(a_v);
		const size_t n = std::min<size_t>(count, f32_out->Length());
		std::memcpy(samples, f32_out->Data(), n * sizeof(float));
	}
	return true;
}

void Shutdown() {
	std::lock_guard<std::mutex> lock(g_mutex);
	for (auto& [id, effect] : g_engine.effects) effect.spec.Reset();
	g_engine.effects.clear();
	g_engine.context.Reset();
	if (g_engine.isolate) {
		g_engine.isolate->Dispose();
		g_engine.isolate = nullptr;
	}
	if (g_engine.v8_started) {
		v8::V8::Dispose();
		v8::V8::DisposePlatform();
		g_engine.platform.reset();
		g_engine.v8_started = false;
	}
}

}  // namespace ServerAudioJs

#else  // !XER_SERVERAUDIO_V8 — engine stub

#include <mutex>

namespace ServerAudioJs {

bool Available() { return false; }

bool Init(std::string* error) {
	*error =
	    "js engine unavailable — rebuild with ENABLE_V8 "
	    "(preset 'v8') to run REGISTER_EFFECT scripts";
	return false;
}

bool LoadScript(const std::string&, const std::string&,
                std::vector<std::string>*, std::string* error) {
	return Init(error);
}

bool HasEffect(const std::string&) { return false; }
std::vector<std::string> ListIds() { return {}; }
bool GetMeta(const std::string&, EffectMeta*) { return false; }
bool Run(const std::string&, float*, size_t, int, int,
         const std::map<std::string, float>&, std::string* error) {
	return Init(error);
}
void Shutdown() {}

}  // namespace ServerAudioJs

#endif
