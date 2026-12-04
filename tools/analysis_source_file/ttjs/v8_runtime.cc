#include "v8_runtime.h"
#include <libplatform/libplatform.h>

namespace asf::ttjs {
namespace {
std::unique_ptr<v8::Platform> g_platform;
int g_engine_users = 0;
}  // namespace

V8Engine::V8Engine() {
    if (g_engine_users++ == 0) {
        v8::V8::InitializeICU();
        g_platform = v8::platform::NewDefaultPlatform();
        v8::V8::InitializePlatform(g_platform.get());
        v8::V8::Initialize();
    }
    initialized_ = true;
}

V8Engine::~V8Engine() {
    if (--g_engine_users == 0) {
        v8::V8::Dispose();
        v8::V8::DisposePlatform();
    }
}

V8Context::V8Context(V8Engine&) {
    v8::Isolate::CreateParams params;
    params.array_buffer_allocator =
        v8::ArrayBuffer::Allocator::NewDefaultAllocator();
    isolate_ = v8::Isolate::New(params);
    v8::Isolate::Scope iscope(isolate_);
    v8::HandleScope hscope(isolate_);
    v8::Local<v8::ObjectTemplate> global = v8::ObjectTemplate::New(isolate_);
    v8::Local<v8::Context> ctx = v8::Context::New(isolate_, nullptr, global);
    context_.Reset(isolate_, ctx);
    v8::Local<v8::Object> exports = v8::Object::New(isolate_);
    exports_.Reset(isolate_, exports);
    // expose as global `exports` — generated bindings attach there.
    ctx->Global()->Set(ctx, v8::String::NewFromUtf8Literal(isolate_, "exports"),
                       exports).Check();
}

V8Context::~V8Context() {
    exports_.Reset();
    context_.Reset();
    isolate_->Dispose();
}

void V8Context::RegisterModule(const std::string& name, const RegisterFn& fn) {
    v8::Isolate::Scope iscope(isolate_);
    v8::HandleScope hscope(isolate_);
    v8::Local<v8::Context> ctx = context_.Get(isolate_);
    v8::Context::Scope cscope(ctx);
    v8::Local<v8::Object> exports = exports_.Get(isolate_);
    v8::Local<v8::Object> module_obj = v8::Object::New(isolate_);
    fn(isolate_, module_obj);
    exports->Set(ctx, v8::String::NewFromUtf8(isolate_, name.data(),
                 v8::NewStringType::kNormal,
                 static_cast<int>(name.size())).ToLocalChecked(),
                 module_obj).Check();
}

bool V8Context::RunScript(const std::string& source, std::string* result_out,
                          std::string* error_out) {
    v8::Isolate::Scope iscope(isolate_);
    v8::HandleScope hscope(isolate_);
    v8::Local<v8::Context> ctx = context_.Get(isolate_);
    v8::Context::Scope cscope(ctx);
    v8::TryCatch trycatch(isolate_);
    v8::Local<v8::String> src = v8::String::NewFromUtf8(
        isolate_, source.data(), v8::NewStringType::kNormal,
        static_cast<int>(source.size())).ToLocalChecked();
    v8::Local<v8::Script> script;
    if (!v8::Script::Compile(ctx, src).ToLocal(&script)) {
        if (error_out) {
            v8::String::Utf8Value e(isolate_, trycatch.Exception());
            *error_out = *e ? *e : "compile error";
        }
        return false;
    }
    v8::Local<v8::Value> result;
    if (!script->Run(ctx).ToLocal(&result)) {
        if (error_out) {
            v8::String::Utf8Value e(isolate_, trycatch.Exception());
            *error_out = *e ? *e : "runtime error";
        }
        return false;
    }
    if (result_out) {
        v8::String::Utf8Value r(isolate_, result);
        *result_out = *r ? *r : "";
    }
    return true;
}

}  // namespace asf::ttjs
