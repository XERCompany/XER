#include "flow_script_import_module.h"

#include <string>
#include <string_view>

// Prefer the full registry when available. Minimal builds only expose the
// three builtins bound by FlowScript::Run, never arbitrary globals.
#if defined(__has_include)
#if __has_include("modules/module_registry.h")
#include "modules/module_registry.h"
#define ENGINE_FLOWSCRIPT_HAS_MODULE_REGISTRY 1
#else
#define ENGINE_FLOWSCRIPT_HAS_MODULE_REGISTRY 0
#endif
#else
#define ENGINE_FLOWSCRIPT_HAS_MODULE_REGISTRY 0
#endif

namespace XER {
namespace flow_script_detail {

void ImportModuleCallback(const v8::FunctionCallbackInfo<v8::Value>& args) {
    v8::Isolate* isolate = args.GetIsolate();
    v8::HandleScope handle_scope(isolate);

    if (args.Length() < 1 || !args[0]->IsString()) {
        isolate->ThrowException(v8::Exception::TypeError(
            v8::String::NewFromUtf8Literal(isolate, "ImportModule expects module name string")));
        return;
    }

    v8::String::Utf8Value module_name_utf8(isolate, args[0]);
    if (*module_name_utf8 == nullptr || module_name_utf8.length() == 0 ||
        std::string_view(*module_name_utf8, module_name_utf8.length()).find('\0') != std::string_view::npos) {
        isolate->ThrowException(v8::Exception::TypeError(
            v8::String::NewFromUtf8Literal(isolate, "Invalid module name")));
        return;
    }

#if ENGINE_FLOWSCRIPT_HAS_MODULE_REGISTRY
    v8::Local<v8::Context> context = isolate->GetCurrentContext();
    std::string error;
    if (!modules::ImportModule(isolate, context, *module_name_utf8, &error)) {
        if (error.empty()) {
            error = "Failed to import module";
        }
        isolate->ThrowException(v8::Exception::Error(
            v8::String::NewFromUtf8(isolate, error.c_str()).ToLocalChecked()));
        return;
    }

    std::string canonical_name = modules::ResolveCanonicalModuleName(*module_name_utf8);
    if (canonical_name.empty()) {
        canonical_name = *module_name_utf8;
    }

    v8::Local<v8::Value> module_value;
    if (!context->Global()
             ->Get(context, v8::String::NewFromUtf8(isolate, canonical_name.c_str()).ToLocalChecked())
             .ToLocal(&module_value)) {
        isolate->ThrowException(v8::Exception::Error(
            v8::String::NewFromUtf8Literal(isolate, "Imported module could not be resolved")));
        return;
    }

    args.GetReturnValue().Set(module_value);
#else
    const std::string_view name(*module_name_utf8, module_name_utf8.length());
    if (name != "console" && name != "Buffer" && name != "EventBus") {
        isolate->ThrowException(v8::Exception::Error(
            v8::String::NewFromUtf8Literal(isolate, "Unknown FlowScript builtin module")));
        return;
    }
    auto context = isolate->GetCurrentContext();
    v8::Local<v8::Value> module;
    if (!context->Global()->Get(context, args[0]).ToLocal(&module)) return;
    if (!module->IsObject()) {
        isolate->ThrowException(v8::Exception::Error(
            v8::String::NewFromUtf8Literal(isolate, "FlowScript builtin is not bound")));
        return;
    }
    args.GetReturnValue().Set(module);
#endif
}

}  // namespace flow_script_detail
}  // namespace XER
