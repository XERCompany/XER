// v8_embed.cc — embedded V8 execution of user translation scripts inside
// ASF. Compiled with chromium clang + libc++ (the v8 ABI toolchain).
#include "v8_embed.h"
#include <v8.h>
#include <libplatform/libplatform.h>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>

namespace {

struct PlatformHolder {
    std::unique_ptr<v8::Platform> platform;
    PlatformHolder() {
        v8::V8::InitializeICU();
        platform = v8::platform::NewDefaultPlatform();
        v8::V8::InitializePlatform(platform.get());
        v8::V8::Initialize();
    }
    ~PlatformHolder() {
        v8::V8::Dispose();
        v8::V8::DisposePlatform();
    }
};

v8::Platform* GetPlatform() {
    static PlatformHolder holder;
    return holder.platform.get();
}

void PrintCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {
    v8::Isolate* isolate = info.GetIsolate();
    for (int i = 0; i < info.Length(); i++) {
        v8::String::Utf8Value str(isolate, info[i]);
        if (*str) printf("%s%s", i ? " " : "", *str);
    }
    printf("\n");
    fflush(stdout);
}

char* DupString(const std::string& s) {
    char* out = static_cast<char*>(malloc(s.size() + 1));
    memcpy(out, s.c_str(), s.size() + 1);
    return out;
}

}  // namespace

char* ttjs_eval(const char* script_source, const char* analysis_json,
                int* ok) {
    if (ok) *ok = 0;
    if (!script_source) return DupString("null script");

    GetPlatform();
    v8::Isolate::CreateParams params;
    params.array_buffer_allocator =
        v8::ArrayBuffer::Allocator::NewDefaultAllocator();
    v8::Isolate* isolate = v8::Isolate::New(params);
    std::string result;
    bool success = false;
    {
        v8::Isolate::Scope isolate_scope(isolate);
        v8::HandleScope handle_scope(isolate);
        v8::Local<v8::Context> context = v8::Context::New(isolate);
        v8::Context::Scope context_scope(context);

        v8::Local<v8::Object> global = context->Global();
        global
            ->Set(context,
                  v8::String::NewFromUtf8Literal(isolate, "print"),
                  v8::FunctionTemplate::New(isolate, PrintCallback)
                      ->GetFunction(context)
                      .ToLocalChecked())
            .Check();

        if (analysis_json) {
            v8::Local<v8::Value> json_obj;
            v8::Local<v8::String> src;
            if (v8::String::NewFromUtf8(isolate, analysis_json,
                                        v8::NewStringType::kNormal)
                    .ToLocal(&src)) {
                v8::Local<v8::Value> parsed;
                if (v8::JSON::Parse(context, src).ToLocal(&parsed)) {
                    global
                        ->Set(context,
                              v8::String::NewFromUtf8Literal(isolate,
                                                             "analysis"),
                              parsed)
                        .Check();
                }
            }
        }

        v8::TryCatch try_catch(isolate);
        v8::Local<v8::String> source;
        if (!v8::String::NewFromUtf8(isolate, script_source,
                                     v8::NewStringType::kNormal)
                 .ToLocal(&source)) {
            result = "failed to read script";
        } else {
            v8::Local<v8::Script> script;
            if (!v8::Script::Compile(context, source).ToLocal(&script)) {
                v8::String::Utf8Value err(isolate, try_catch.Exception());
                result = std::string("compile error: ") + *err;
                try_catch.Reset();
            } else {
                v8::Local<v8::Value> value;
                if (!script->Run(context).ToLocal(&value)) {
                    v8::String::Utf8Value err(isolate,
                                              try_catch.Exception());
                    result = std::string("runtime error: ") + *err;
                    try_catch.Reset();
                } else {
                    success = true;
                    if (!value->IsUndefined()) {
                        v8::String::Utf8Value utf8(isolate, value);
                        result = *utf8 ? *utf8 : "";
                    }
                }
            }
        }
    }
    isolate->Dispose();
    delete params.array_buffer_allocator;
    if (ok) *ok = success ? 1 : 0;
    return DupString(result);
}

void ttjs_free_string(char* s) { free(s); }
