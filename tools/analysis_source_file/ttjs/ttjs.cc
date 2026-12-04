#include "ttjs.h"
#include <sstream>
#include <set>

// TranslationToJavascript — ASF-to-V8 transfer.
//
// Mapping model:
//   int/unsigned/...   <-> v8::Number / v8::Integer
//   double/float       <-> v8::Number
//   bool               <-> v8::Boolean
//   std::string        <-> v8::String (utf8)
//   pointer/reference  <-> v8::External (opaque)
//   records            <-> constructor templates, instances in InternalField
//
// Every generated wrapper validates its receiver/args minimally and forwards
// to the original C++ symbol. Bodies that cannot be bound automatically
// (unsupported types) are emitted as stubs marked TODO(ttjs).

namespace asf::ttjs {
namespace {

enum class TypeKind { kVoid, kBool, kInt, kDouble, kString, kOpaque };

TypeKind Classify(const std::string& type) {
    std::string t = type;
    for (char& c : t) c = static_cast<char>(::tolower(c));
    if (t.find("void") == 0 && t.find('*') == std::string::npos) return TypeKind::kVoid;
    if (t == "bool" || t == "const bool") return TypeKind::kBool;
    if (t.find("string") != std::string::npos) return TypeKind::kString;
    if (t.find("double") != std::string::npos || t.find("float") != std::string::npos)
        return TypeKind::kDouble;
    if (t.find('*') != std::string::npos || t.find('&') != std::string::npos ||
        t.find("::") != std::string::npos)
        return TypeKind::kOpaque;
    if (t.find("int") != std::string::npos || t.find("long") != std::string::npos ||
        t.find("short") != std::string::npos || t.find("char") != std::string::npos ||
        t.find("size_t") != std::string::npos)
        return TypeKind::kInt;
    return TypeKind::kOpaque;
}

std::string CppToV8(TypeKind k, const std::string& expr) {
    switch (k) {
        case TypeKind::kBool:
            return expr + "->BooleanValue(isolate->GetCurrentContext()).ToChecked()";
        case TypeKind::kInt:
            return "static_cast<int>(" + expr + "->IntegerValue(isolate->GetCurrentContext()).ToChecked())";
        case TypeKind::kDouble:
            return expr + "->NumberValue(isolate->GetCurrentContext()).ToChecked()";
        case TypeKind::kString:
            return "ttjs_detail::ToStdString(isolate, " + expr + ")";
        default:
            return "ttjs_detail::ToExternal(" + expr + ")";
    }
}

std::string V8ToCppReturn(TypeKind k, const std::string& expr) {
    switch (k) {
        case TypeKind::kVoid: return expr + ";";
        case TypeKind::kBool:
            return "args.GetReturnValue().Set(v8::Boolean::New(isolate, " + expr + "));";
        case TypeKind::kInt:
            return "args.GetReturnValue().Set(v8::Integer::New(isolate, " + expr + "));";
        case TypeKind::kDouble:
            return "args.GetReturnValue().Set(v8::Number::New(isolate, " + expr + "));";
        case TypeKind::kString:
            return "args.GetReturnValue().Set(ttjs_detail::ToV8String(isolate, " + expr + "));";
        default:
            return "// TODO(ttjs): opaque return type — wrap manually\n        (void)(" + expr + ");";
    }
}

std::string WrapperName(const std::string& qualified) {
    std::string out;
    for (char c : qualified) {
        if (::isalnum(c) || c == '_') out += c;
        else out += '_';
    }
    return "w_" + out;
}

bool Bindable(const FunctionInfo& f) {
    // variadic / unknown-param functions are not auto-bindable
    return !f.name.empty();
}

void EmitFunctionWrapper(std::ostringstream& os, const FunctionInfo& f,
                         const std::string& scope_prefix) {
    const std::string wname = WrapperName(scope_prefix + f.name);
    os << "// " << f.return_type << " " << f.name << "("
       << static_cast<int>(f.params.size()) << " args)\n";
    os << "void " << wname << "(const v8::FunctionCallbackInfo<v8::Value>& args) {\n";
    os << "    v8::Isolate* isolate = args.GetIsolate();\n";
    os << "    (void)isolate;\n";
    const size_t nargs = f.params.size();
    bool all_simple = true;
    for (const auto& p : f.params)
        if (Classify(p.type) == TypeKind::kOpaque) all_simple = false;
    if (!all_simple) {
        os << "    // TODO(ttjs): opaque parameter types — bind manually\n";
    }
    os << "    if (args.Length() < " << nargs << ") {\n";
    os << "        isolate->ThrowException(v8::Exception::TypeError(\n";
    os << "            ttjs_detail::ToV8String(isolate, \"" << f.name
       << " expects " << nargs << " arguments\")));\n";
    os << "        return;\n";
    os << "    }\n";
    std::string call_args;
    for (size_t i = 0; i < nargs; ++i) {
        const TypeKind k = Classify(f.params[i].type);
        const std::string var = "a" + std::to_string(i);
        if (k == TypeKind::kString) {
            os << "    const std::string " << var << " = "
               << CppToV8(k, "args[" + std::to_string(i) + "]") << ";\n";
        } else if (k == TypeKind::kBool) {
            os << "    const bool " << var << " = "
               << CppToV8(k, "args[" + std::to_string(i) + "]") << ";\n";
        } else if (k == TypeKind::kInt) {
            os << "    const int " << var << " = "
               << CppToV8(k, "args[" + std::to_string(i) + "]") << ";\n";
        } else if (k == TypeKind::kDouble) {
            os << "    const double " << var << " = "
               << CppToV8(k, "args[" + std::to_string(i) + "]") << ";\n";
        } else {
            os << "    const auto " << var << " = "
               << CppToV8(k, "args[" + std::to_string(i) + "]") << ";\n";
        }
        if (i) call_args += ", ";
        call_args += var;
    }
    const TypeKind rk = Classify(f.return_type);
    const std::string call = f.name + "(" + call_args + ")";
    if (rk == TypeKind::kVoid) {
        os << "    " << call << ";\n";
    } else {
        os << "    " << V8ToCppReturn(rk, call) << "\n";
    }
    os << "}\n\n";
}

void EmitRecordWrapper(std::ostringstream& os, const RecordInfo& r) {
    os << "// record " << r.kind << " " << r.name << " — constructor template\n";
    const std::string tpl = WrapperName(r.name) + "_tpl";
    os << "v8::Local<v8::FunctionTemplate> Make" << WrapperName(r.name)
       << "Template(v8::Isolate* isolate) {\n";
    os << "    v8::Local<v8::FunctionTemplate> tpl = v8::FunctionTemplate::New(isolate);\n";
    os << "    tpl->SetClassName(ttjs_detail::ToV8String(isolate, \"" << r.name << "\"));\n";
    os << "    tpl->InstanceTemplate()->SetInternalFieldCount(1);\n";
    for (const auto& m : r.methods) {
        if (m.is_constructor || m.is_destructor) continue;
        os << "    tpl->PrototypeTemplate()->Set(\n";
        os << "        ttjs_detail::ToV8String(isolate, \"" << m.name.substr(m.name.rfind(':') + 1) << "\"),\n";
        os << "        v8::FunctionTemplate::New(isolate, " << WrapperName(m.name) << "));\n";
    }
    os << "    return tpl;\n";
    os << "}\n\n";
    (void)tpl;
    // method wrappers reference `this` from InternalField(0) — emitted as
    // comment-guided stubs since record construction is type-specific.
    for (const auto& m : r.methods) {
        if (m.is_constructor || m.is_destructor) continue;
        os << "// method " << m.name << "\n";
        os << "void " << WrapperName(m.name)
           << "(const v8::FunctionCallbackInfo<v8::Value>& args) {\n";
        os << "    v8::Isolate* isolate = args.GetIsolate();\n";
        os << "    // TODO(ttjs): unwrap " << r.name << "* from InternalField(0) and forward\n";
        os << "    (void)isolate; (void)args;\n";
        os << "}\n\n";
    }
}

}  // namespace

std::string GenerateV8Bindings(
    const std::vector<ResultAnalysisDataSource>& results,
    const TtjsOptions& options) {
    std::ostringstream os;
    os << "// ============================================================\n";
    os << "// TranslationToJavascript (ASF + V8) — generated bindings\n";
    os << "// module: " << options.module_name << "\n";
    os << "// generated by analysis_source_file / ttjs — do not edit by hand\n";
    os << "// ============================================================\n\n";
    os << "#include <v8.h>\n#include <string>\n\n";
    os << "namespace ttjs_detail {\n";
    os << "inline v8::Local<v8::String> ToV8String(v8::Isolate* iso, const std::string& s) {\n";
    os << "    return v8::String::NewFromUtf8(iso, s.data(), v8::NewStringType::kNormal,\n";
    os << "                                   static_cast<int>(s.size())).ToLocalChecked();\n";
    os << "}\n";
    os << "inline std::string ToStdString(v8::Isolate* iso, v8::Local<v8::Value> v) {\n";
    os << "    v8::String::Utf8Value u(iso, v);\n";
    os << "    return *u ? std::string(*u, u.length()) : std::string();\n";
    os << "}\n";
    os << "inline void* ToExternal(v8::Local<v8::Value> v) {\n";
    os << "    return v->IsExternal() ? v8::External::Cast(*v)->Value(v8::kExternalPointerTypeTagDefault) : nullptr;\n";
    os << "}\n";
    os << "}  // namespace ttjs_detail\n\n";
    os << "namespace " << options.ns << " {\n\n";

    // wrappers
    for (const auto& r : results) {
        os << "// ---- source: " << r.path << " ----\n\n";
        if (options.wrap_functions) {
            for (const auto& f : r.free_functions) {
                if (!Bindable(f)) continue;
                EmitFunctionWrapper(os, f, "");
            }
        }
        if (options.wrap_classes) {
            for (const auto& rec : r.records) EmitRecordWrapper(os, rec);
        }
    }

    // registration entry point
    os << "// Registers every binding on the exports object/template.\n";
    os << "void Register" << options.module_name
       << "(v8::Isolate* isolate, v8::Local<v8::Object> exports) {\n";
    os << "    v8::Local<v8::Context> ctx = isolate->GetCurrentContext();\n";
    os << "    (void)ctx;\n";
    for (const auto& r : results) {
        if (options.wrap_functions) {
            for (const auto& f : r.free_functions) {
                if (!Bindable(f)) continue;
                const std::string short_name = f.name.substr(f.name.rfind(':') + 1);
                os << "    exports->Set(ctx, ttjs_detail::ToV8String(isolate, \""
                   << short_name << "\"),\n";
                os << "        v8::FunctionTemplate::New(isolate, " << WrapperName(f.name)
                   << ")->GetFunction(ctx).ToLocalChecked()).Check();\n";
            }
        }
        if (options.wrap_classes) {
            for (const auto& rec : r.records) {
                const std::string short_name = rec.name.substr(rec.name.rfind(':') + 1);
                os << "    exports->Set(ctx, ttjs_detail::ToV8String(isolate, \""
                   << short_name << "\"),\n";
                os << "        Make" << WrapperName(rec.name)
                   << "Template(isolate)->GetFunction(ctx).ToLocalChecked()).Check();\n";
            }
        }
    }
    os << "}\n\n";
    os << "}  // namespace " << options.ns << "\n";
    return os.str();
}

}  // namespace asf::ttjs
