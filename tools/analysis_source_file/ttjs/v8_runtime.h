// v8_runtime.h — real embedded V8 engine runtime for the ttjs transfer
// system. Full V8 API: platform + isolate lifecycle, script execution,
// module registration. Not text generation — a live JS engine.
#pragma once
#include <v8.h>
#include <functional>
#include <memory>
#include <string>

namespace asf::ttjs {

// Process-wide V8 platform/engine lifecycle.
class V8Engine {
public:
    V8Engine();
    ~V8Engine();
    V8Engine(const V8Engine&) = delete;
    V8Engine& operator=(const V8Engine&) = delete;
    bool ok() const { return initialized_; }
private:
    bool initialized_ = false;
};

// One isolate + context a module can be registered into and scripts run.
class V8Context {
public:
    explicit V8Context(V8Engine& engine);
    ~V8Context();

    // Registration hook: host-generated ttjs bindings register their
    // functions/classes on the exports object of the global context.
    using RegisterFn = std::function<void(v8::Isolate*, v8::Local<v8::Object>)>;
    void RegisterModule(const std::string& name, const RegisterFn& fn);

    // Executes JavaScript source; returns true on success. On exception
    // the message is placed into error_out (when non-null). The script
    // result converted to a UTF8 string is placed into result_out.
    bool RunScript(const std::string& source, std::string* result_out,
                   std::string* error_out);

    v8::Isolate* isolate() const { return isolate_; }

private:
    v8::Isolate* isolate_ = nullptr;
    v8::Persistent<v8::Context> context_;
    v8::Persistent<v8::Object> exports_;
};

}  // namespace asf::ttjs
