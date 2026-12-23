// shell_render.cc — see shell_render.h. Compiled ONLY into
// xer_browser_shell.exe: CefExecuteProcess runs this in every CEF
// subprocess (renderer/GPU/utility); the render handler injects the
// `xer` object into each new V8 context so web pages can reach the
// src/ API commands registered in the browser process.
#include "shell_render.h"

#if defined(XER_HAS_CEF)
#include <map>
#include <memory>

#include "cef_media.h"
#include "include/cef_browser.h"
#include "include/cef_process_message.h"
#include "include/cef_render_process_handler.h"
#include "include/cef_v8.h"

namespace XER::Cef {
namespace {

// Outstanding xer.call promises. Everything here lives on the renderer
// thread (OnContextCreated / V8 Execute / OnProcessMessageReceived all
// fire there) — no locking needed.
struct PendingCall {
    CefRefPtr<CefV8Context> context;
    CefRefPtr<CefV8Value> promise;
};
std::map<int, PendingCall> g_pending;
int g_next_call_id = 0;

// Video-scanning state. One VideoScanner per V8 context — frames arrive
// through xer.scanFrame from the injected capture loop and hits travel
// renderer -> browser as tiny xer_scan_hit messages; pixel data never
// crosses the process boundary. g_scan_enabled mirrors the browser
// settings toggle (xer_scan_config broadcast); disabled renderers skip
// the capture loop entirely, so the feature costs nothing when off.
bool g_scan_enabled = true;

struct ScanState {
    CefRefPtr<CefFrame> frame;
    std::unique_ptr<VideoScanner> scanner;
};
std::map<CefRefPtr<CefV8Context>, ScanState> g_scans;

void SendScanHit(CefRefPtr<CefFrame> frame, const ScannedCode& code) {
    CefRefPtr<CefProcessMessage> msg =
        CefProcessMessage::Create("xer_scan_hit");
    CefRefPtr<CefListValue> a = msg->GetArgumentList();
    a->SetString(0, code.text);
    a->SetString(1, code.format);
    a->SetDouble(2, code.corners[0][0]);
    a->SetDouble(3, code.corners[0][1]);
    a->SetDouble(4, code.corners[2][0]);
    a->SetDouble(5, code.corners[2][1]);
    frame->SendProcessMessage(PID_BROWSER, msg);
}

void SendCallToBrowser(CefRefPtr<CefFrame> frame, int id,
                       const CefString& command,
                       const CefString& args_json) {
    CefRefPtr<CefProcessMessage> msg =
        CefProcessMessage::Create("xer_call");
    CefRefPtr<CefListValue> a = msg->GetArgumentList();
    a->SetInt(0, id);
    a->SetString(1, command);
    a->SetString(2, args_json);
    frame->SendProcessMessage(PID_BROWSER, msg);
}

// V8 handler bound to one (browser, frame, context) triple — a fresh
// instance is created per OnContextCreated so frame identity can never
// cross wires.
class XERV8Handler final : public CefV8Handler {
public:
    XERV8Handler(CefRefPtr<CefBrowser> browser,
                 CefRefPtr<CefFrame> frame,
                 CefRefPtr<CefV8Context> context)
        : browser_(std::move(browser)),
          frame_(std::move(frame)),
          context_(std::move(context)) {}

    bool Execute(const CefString& name, CefRefPtr<CefV8Value>,
                 const CefV8ValueList& arguments,
                 CefRefPtr<CefV8Value>& retval,
                 CefString& exception) override {
        if (name == "version") {
            retval = CefV8Value::CreateString("XERBrowserShell/1.0");
            return true;
        }
        if (name == "log") {
            // Fire-and-forget: routed through xer_call with a pending
            // id that is never resolved — the reply is dropped.
            const CefString text =
                arguments.empty() ? CefString()
                                  : JsonStringify(arguments[0]);
            SendCallToBrowser(frame_, ++g_next_call_id, "xer.log",
                              text);
            return true;
        }
        if (name == "call") {
            if (arguments.empty() || !arguments[0]->IsString()) {
                exception = "xer.call(command[, args]) — command must "
                            "be a string";
                return true;
            }
            const CefString payload =
                arguments.size() > 1 ? JsonStringify(arguments[1])
                                     : CefString("{}");
            const int id = ++g_next_call_id;
            CefRefPtr<CefV8Value> promise =
                CefV8Value::CreatePromise();
            g_pending[id] = {context_, promise};
            SendCallToBrowser(frame_, id,
                              arguments[0]->GetStringValue(), payload);
            retval = promise;
            return true;
        }
        if (name == "scanEnabled") {
            retval = CefV8Value::CreateBool(g_scan_enabled);
            return true;
        }
        if (name == "scanFrame") {
            // xer.scanFrame(arrayBuffer, width, height) — RGBA pixels out
            // of a canvas capture. Binary data stays inside the renderer;
            // only detection hits cross to the browser process.
            if (!g_scan_enabled) {
                return true;   // settings toggle off — frames dropped free
            }
            if (arguments.size() < 3 || !arguments[0]->IsArrayBuffer() ||
                !arguments[1]->IsInt() || !arguments[2]->IsInt()) {
                exception = "xer.scanFrame(buffer, width, height) — "
                            "ArrayBuffer plus dimensions expected";
                return true;
            }
            const int w = arguments[1]->GetIntValue();
            const int h = arguments[2]->GetIntValue();
            CefRefPtr<CefV8Value> buf = arguments[0];
            const size_t need = static_cast<size_t>(w) * h * 4;
            if (w < 8 || h < 8 || buf->GetArrayBufferByteLength() < need) {
                return true;   // malformed capture — skip silently
            }
            auto it = g_scans.find(context_);
            if (it == g_scans.end()) {
                return true;   // context not registered (released)
            }
            it->second.scanner->PushFrameRGBA(
                static_cast<const uint8_t*>(buf->GetArrayBufferData()),
                w, h);
            return true;
        }
        return false;
    }

private:
    // JSON.stringify(value) through the page's own JSON global — the
    // only safe way to serialize arbitrary V8 values.
    CefString JsonStringify(CefRefPtr<CefV8Value> value) {
        CefRefPtr<CefV8Value> global = context_->GetGlobal();
        CefRefPtr<CefV8Value> json = global->GetValue("JSON");
        if (json == nullptr || !json->IsObject()) {
            return "null";
        }
        CefRefPtr<CefV8Value> fn = json->GetValue("stringify");
        if (fn == nullptr || !fn->IsFunction()) {
            return "null";
        }
        CefV8ValueList a{value};
        CefRefPtr<CefV8Value> r = fn->ExecuteFunction(nullptr, a);
        return r != nullptr && r->IsString() ? r->GetStringValue()
                                            : CefString("null");
    }

    CefRefPtr<CefBrowser> browser_;
    CefRefPtr<CefFrame> frame_;
    CefRefPtr<CefV8Context> context_;

    XERV8Handler(const XERV8Handler&) = delete;
    XERV8Handler& operator=(const XERV8Handler&) = delete;

    IMPLEMENT_REFCOUNTING(XERV8Handler);
};

class XERBrowserShellApp final : public CefApp,
                                 public CefBrowserProcessHandler,
                                 public CefRenderProcessHandler {
public:
    XERBrowserShellApp() = default;

    CefRefPtr<CefBrowserProcessHandler> GetBrowserProcessHandler()
        override {
        return this;
    }
    CefRefPtr<CefRenderProcessHandler> GetRenderProcessHandler()
        override {
        return this;
    }

    // ---- browser process ----
    void OnContextInitialized() override {}

    // ---- render process ----
    void OnContextCreated(CefRefPtr<CefBrowser> browser,
                          CefRefPtr<CefFrame> frame,
                          CefRefPtr<CefV8Context> context) override {
        CefRefPtr<XERV8Handler> handler =
            new XERV8Handler(browser, frame, context);
        CefRefPtr<CefV8Value> xer =
            CefV8Value::CreateObject(nullptr, nullptr);
        xer->SetValue("call",
                      CefV8Value::CreateFunction("call", handler),
                      V8_PROPERTY_ATTRIBUTE_NONE);
        xer->SetValue("version",
                      CefV8Value::CreateFunction("version", handler),
                      V8_PROPERTY_ATTRIBUTE_NONE);
        xer->SetValue("log",
                      CefV8Value::CreateFunction("log", handler),
                      V8_PROPERTY_ATTRIBUTE_NONE);
        xer->SetValue("scanFrame",
                      CefV8Value::CreateFunction("scanFrame", handler),
                      V8_PROPERTY_ATTRIBUTE_NONE);
        xer->SetValue("scanEnabled",
                      CefV8Value::CreateFunction("scanEnabled", handler),
                      V8_PROPERTY_ATTRIBUTE_NONE);
        context->GetGlobal()->SetValue("xer", xer,
                                       V8_PROPERTY_ATTRIBUTE_NONE);

        // Per-context scanner: hits travel to the browser process with
        // the frame identity this context belongs to.
        ScanState scan;
        scan.frame = frame;
        CefRefPtr<CefFrame> hit_frame = frame;
        scan.scanner = std::make_unique<VideoScanner>(
            [hit_frame](const ScannedCode& code) {
                SendScanHit(hit_frame, code);
            });
        scan.scanner->SetEnabled(g_scan_enabled);
        g_scans[context] = std::move(scan);

        // Convenience wrapper plus the video capture loop. The loop runs
        // at 2fps — plenty for codes that persist across frames — draws
        // the first playing video into a capped canvas and ships raw RGBA
        // straight into the native scanFrame binding. Everything is gated
        // on xer.scanEnabled() so the browser settings toggle costs zero
        // CPU when the feature is off.
        CefRefPtr<CefV8Value> eval_ret;
        CefRefPtr<CefV8Exception> eval_exc;
        context->Eval(
            "xer.callJson=function(c,a){return xer.call(c,a).then("
            "function(s){try{return JSON.parse(s)}catch(e){return "
            "{ok:false,error:'invalid result json',raw:s}}})};"
            "(function(){"
            "var cv=null,cx=null;"
            "function scan(){"
            "if(!xer.scanEnabled())return;"
            "var vs=document.querySelectorAll('video');"
            "for(var i=0;i<vs.length;i++){var v=vs[i];"
            "if(v.readyState<2||v.paused||v.videoWidth<64)continue;"
            "var w=Math.min(480,v.videoWidth);"
            "var h=Math.round(w*v.videoHeight/v.videoWidth);"
            "if(!cv){cv=document.createElement('canvas');"
            "cx=cv.getContext('2d',{willReadFrequently:true});}"
            "cv.width=w;cv.height=h;"
            "try{cx.drawImage(v,0,0,w,h);"
            "var d=cx.getImageData(0,0,w,h);"
            "xer.scanFrame(d.data.buffer,w,h);}catch(e){}"
            "break;}"
            "}"
            "setInterval(scan,500);"
            "})();",
            "xer://shell", 0, eval_ret, eval_exc);
    }

    void OnContextReleased(CefRefPtr<CefBrowser>,
                           CefRefPtr<CefFrame>,
                           CefRefPtr<CefV8Context> context) override {
        for (auto it = g_pending.begin(); it != g_pending.end();) {
            if (it->second.context->IsSame(context)) {
                it = g_pending.erase(it);
            } else {
                ++it;
            }
        }
        for (auto it = g_scans.begin(); it != g_scans.end();) {
            if (it->first->IsSame(context)) {
                it = g_scans.erase(it);
            } else {
                ++it;
            }
        }
    }

    bool OnProcessMessageReceived(
        CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>,
        CefProcessId, CefRefPtr<CefProcessMessage> message) override {
        if (message->GetName() == "xer_scan_config") {
            // Browser settings broadcast: flip every live scanner and the
            // flag future contexts inherit. The capture loop in the page
            // self-skips on the next tick.
            CefRefPtr<CefListValue> a = message->GetArgumentList();
            g_scan_enabled = a && a->GetSize() >= 1 && a->GetBool(0);
            for (auto& [ctx, scan] : g_scans) {
                scan.scanner->SetEnabled(g_scan_enabled);
            }
            return true;
        }
        if (message->GetName() != "xer_result") {
            return false;
        }
        CefRefPtr<CefListValue> a = message->GetArgumentList();
        if (!a || a->GetSize() < 3) {
            return true;
        }
        const int id = a->GetInt(0);
        const auto it = g_pending.find(id);
        if (it == g_pending.end()) {
            return true;   // xer.log fire-and-forget, or dead context
        }
        PendingCall pending = std::move(it->second);
        g_pending.erase(it);
        const bool ok = a->GetBool(1);
        const CefString payload = a->GetString(2);
        pending.context->Enter();
        if (ok) {
            pending.promise->ResolvePromise(
                CefV8Value::CreateString(payload));
        } else {
            pending.promise->RejectPromise(payload);
        }
        pending.context->Exit();
        return true;
    }

    XERBrowserShellApp(const XERBrowserShellApp&) = delete;
    XERBrowserShellApp& operator=(const XERBrowserShellApp&) = delete;

private:
    IMPLEMENT_REFCOUNTING(XERBrowserShellApp);
};

}  // namespace

CefRefPtr<CefApp> CreateBrowserShellApp() {
    return new XERBrowserShellApp();
}

}  // namespace XER::Cef
#endif  // XER_HAS_CEF
