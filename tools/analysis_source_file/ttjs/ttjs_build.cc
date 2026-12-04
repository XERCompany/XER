#include "ttjs_build.h"
#include "ttjs.h"
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

namespace asf::ttjs {
namespace {

// Shell main: embeds the real V8 engine (v8_runtime copy-inline to keep the
// host project self-contained), registers the generated module bindings and
// executes entry.js.
const char* kShellMain = R"SHELL(// ttjs_shell — generated V8 host executable (ASF + V8 transfer system).
#include <libplatform/libplatform.h>
#include <v8.h>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

namespace ttjs {
void RegisterGeneratedModule(v8::Isolate* isolate, v8::Local<v8::Object> exports);
}

static std::string ReadFile(const char* path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream ss; ss << in.rdbuf();
    return ss.str();
}

int main(int argc, char** argv) {
    v8::V8::InitializeICU();
    std::unique_ptr<v8::Platform> platform = v8::platform::NewDefaultPlatform();
    v8::V8::InitializePlatform(platform.get());
    v8::V8::Initialize();

    int rc = 0;
    {
        v8::Isolate::CreateParams params;
        params.array_buffer_allocator =
            v8::ArrayBuffer::Allocator::NewDefaultAllocator();
        v8::Isolate* isolate = v8::Isolate::New(params);
        {
            v8::Isolate::Scope iscope(isolate);
            v8::HandleScope hscope(isolate);
            v8::Local<v8::Context> ctx = v8::Context::New(isolate);
            v8::Context::Scope cscope(ctx);

            v8::Local<v8::Object> exports = v8::Object::New(isolate);
            ttjs::RegisterGeneratedModule(isolate, exports);
            ctx->Global()->Set(ctx,
                v8::String::NewFromUtf8Literal(isolate, "exports"), exports).Check();

            const char* entry = argc > 1 ? argv[1] : "entry.js";
            const std::string source = ReadFile(entry);
            if (source.empty()) {
                std::cerr << "ttjs_shell: cannot read " << entry << "\n";
                rc = 2;
            } else {
                v8::TryCatch trycatch(isolate);
                v8::Local<v8::String> src = v8::String::NewFromUtf8(
                    isolate, source.data(), v8::NewStringType::kNormal,
                    static_cast<int>(source.size())).ToLocalChecked();
                v8::Local<v8::Script> script;
                if (!v8::Script::Compile(ctx, src).ToLocal(&script)) {
                    v8::String::Utf8Value e(isolate, trycatch.Exception());
                    std::cerr << "compile error: " << (*e ? *e : "?") << "\n";
                    rc = 1;
                } else {
                    v8::Local<v8::Value> result;
                    if (!script->Run(ctx).ToLocal(&result)) {
                        v8::String::Utf8Value e(isolate, trycatch.Exception());
                        std::cerr << "runtime error: " << (*e ? *e : "?") << "\n";
                        rc = 1;
                    } else {
                        v8::String::Utf8Value r(isolate, result);
                        std::cout << (*r ? *r : "") << "\n";
                    }
                }
            }
        }
        isolate->Dispose();
    }

    v8::V8::Dispose();
    v8::V8::DisposePlatform();
    return rc;
}
)SHELL";

// Runtime-side registration adapter: the generated bindings expose
// Register<Module>(isolate, exports); the shell calls a fixed name.
const char* kRegisterAdapter = R"ADAPT(
namespace ttjs {
void RegisterGeneratedModule(v8::Isolate* isolate, v8::Local<v8::Object> exports) {
    Register%MODULE%(isolate, exports);
}
}  // namespace ttjs
)ADAPT";

}  // namespace

bool EmitV8HostProject(const std::vector<ResultAnalysisDataSource>& results,
                       const std::vector<std::string>& source_files,
                       const std::string& out_dir,
                       const TtjsBuildOptions& options,
                       std::string* error_out) {
    std::error_code ec;
    fs::create_directories(out_dir, ec);
    if (ec) {
        if (error_out) *error_out = "cannot create " + out_dir;
        return false;
    }

    // 1. bindings from the ASF analysis
    TtjsOptions gopt;
    gopt.module_name = options.module_name;
    gopt.ns = options.ns;
    std::string bindings = GenerateV8Bindings(results, gopt);

    // registration adapter tail
    std::string adapter = kRegisterAdapter;
    const std::string marker = "%MODULE%";
    adapter.replace(adapter.find(marker), marker.size(), options.module_name);
    bindings += adapter;

    // original sources must be visible — include them by absolute path so
    // the generated TU is self-sufficient.
    {
        std::ostringstream inc;
        for (const auto& f : source_files) {
            fs::path p = fs::absolute(f, ec);
            fs::path hdr = p;
            hdr.replace_extension(".h");
            if (fs::exists(hdr, ec))
                inc << "#include \"" << hdr.string() << "\"\n";
        }
        const std::string incs = inc.str();
        const std::string anchor = "#include <v8.h>\n#include <string>\n";
        const size_t pos = bindings.find(anchor);
        if (!incs.empty() && pos != std::string::npos)
            bindings.insert(pos + anchor.size(), "\n// original declarations\n" + incs);
    }

    {
        std::ofstream out(fs::path(out_dir) / "ttjs_bindings.cc", std::ios::binary);
        out << bindings;
    }
    {
        std::ofstream out(fs::path(out_dir) / "ttjs_shell.cc", std::ios::binary);
        out << kShellMain;
    }

    // 2. build script — real compile+link against libv8_monolith using
    //    the same toolchain that built v8 (chromium clang + libc++ +
    //    rust temporal rlibs extracted from v8_monolith.ninja).
    {
        std::ostringstream sh;
        sh << "#!/usr/bin/env bash\nset -e\ncd \"$(dirname \"$0\")\"\n";
        sh << "# v8 toolchain auto-discovery: the v8 build tree next to libv8_monolith.a\n";
        sh << "V8_INCLUDE=\"" << options.v8_include << "\"\n";
        sh << "V8_LIB=\"" << options.v8_lib << "\"\n";
        sh << "OBJDIR=\"$(dirname \"$V8_LIB\")\"\n";
        sh << "OUTDIR=\"$(cd \"$OBJDIR/..\" && pwd)\"\n";
        sh << "V8SRC=\"$(cd \"$OUTDIR/../..\" && pwd)\"\n";
        sh << "CXX=\"${CXX:-$V8SRC/third_party/llvm-build/Release+Asserts/bin/clang++}\"\n";
        sh << "[ -x \"$CXX\" ] || CXX=clang++\n";
        sh << "RLIBS=$(grep -m1 '^  rlibs' \"$OUTDIR/obj/v8_monolith.ninja\" 2>/dev/null | sed 's/^  rlibs = //')\n";
        sh << "SRCS=\"ttjs_bindings.cc ttjs_shell.cc";
        for (const auto& f : source_files) {
            fs::path p = fs::absolute(f, ec);
            sh << " " << p.string();
        }
        sh << "\"\n";
        sh << "(cd \"$OUTDIR\" && \"$CXX\" -std=c++20 -O1 -fuse-ld=lld \\\n";
        sh << "    -nostdinc++ \\\n";
        sh << "    -I\"$V8SRC/third_party/libc++/src/include\" \\\n";
        sh << "    -I\"$V8SRC/buildtools/third_party/libc++\" \\\n";
        sh << "    -D_LIBCPP_HARDENING_MODE=_LIBCPP_HARDENING_MODE_NONE \\\n";
        sh << "    -o \"$OLDPWD/ttjs_host\" \"$OLDPWD\"/ttjs_bindings.cc \"$OLDPWD\"/ttjs_shell.cc";
        for (const auto& f : source_files) {
            fs::path p = fs::absolute(f, ec);
            sh << " " << p.string();
        }
        sh << " \\\n";
        sh << "    -I\"$V8_INCLUDE\" -DV8_COMPRESS_POINTERS \\\n";
        sh << "    -Wl,--start-group obj/libv8_monolith.a obj/libv8_libplatform.a \\\n";
        sh << "    obj/buildtools/third_party/libc++/libc++.a \\\n";
        sh << "    obj/buildtools/third_party/libc++abi/libc++abi.a \\\n";
        sh << "    $RLIBS -Wl,--end-group -lpthread -ldl -lm)\n";
        sh << "echo \"built: ttjs_host — run: ./ttjs_host entry.js\"\n";
        std::ofstream out(fs::path(out_dir) / "build.sh", std::ios::binary);
        out << sh.str();
        fs::permissions(fs::path(out_dir) / "build.sh",
                        fs::perms::owner_all | fs::perms::group_read |
                            fs::perms::others_read, ec);
    }

    // 3. entry.js — smoke script calling the first bindable functions with
    //    trivial arguments, so the host runs meaningfully out of the box.
    {
        std::ostringstream js;
        js << "// entry.js — generated smoke script\n";
        js << "(function() {\n";
        js << "  const keys = Object.keys(exports).length ? Object.keys(exports) : [];\n";
        bool any = false;
        for (const auto& r : results) {
            for (const auto& f : r.free_functions) {
                const std::string short_name = f.name.substr(f.name.rfind(':') + 1);
                std::string callargs;
                bool ok = true;
                for (size_t i = 0; i < f.params.size(); ++i) {
                    std::string t = f.params[i].type;
                    for (char& c : t) c = static_cast<char>(::tolower(c));
                    if (i) callargs += ", ";
                    if (t.find("string") != std::string::npos) callargs += "\"test\"";
                    else if (t.find("bool") != std::string::npos) callargs += "true";
                    else if (t.find("double") != std::string::npos ||
                             t.find("float") != std::string::npos) callargs += "0.5";
                    else if (t.find("int") != std::string::npos ||
                             t.find("long") != std::string::npos ||
                             t.find("char") != std::string::npos ||
                             t.find("short") != std::string::npos) callargs += "1";
                    else { ok = false; break; }
                }
                if (!ok) continue;
                js << "  print_result = exports." << short_name << "(" << callargs << ");\n";
                any = true;
                break;
            }
            if (any) break;
        }
        if (!any) js << "  print_result = \"no auto-callable functions\";\n";
        js << "  return print_result;\n";
        js << "})();\n";
        std::ofstream out(fs::path(out_dir) / "entry.js", std::ios::binary);
        out << js.str();
    }
    return true;
}

}  // namespace asf::ttjs
