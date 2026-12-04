// ttjs — self-contained bidirectional C++ <-> JavaScript translator.
// No dependency on analysis_source_file: own clang C++ API (libtooling)
// AST analysis with function-body extraction and statement translation,
// plus an embedded V8 engine for the JS -> C++ direction.
//
//   ttjs /Input file.cc /Output file.js   C++ -> JavaScript
//   ttjs /Input file.js /Output file.cc   JavaScript -> C++

#include "clang/AST/ASTConsumer.h"
#include "clang/AST/RecursiveASTVisitor.h"
#include "clang/Frontend/CompilerInstance.h"
#include "clang/Frontend/FrontendAction.h"
#include "clang/Tooling/Tooling.h"
#include "llvm/Support/raw_ostream.h"

#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "../../tools/analysis_source_file/ttjs/v8_embed.h"

namespace {

// ---------------------------------------------------------------------------
// C++ statement -> JavaScript translation (recursive clang AST walk)
// ---------------------------------------------------------------------------

class JsEmitter {
public:
    explicit JsEmitter(clang::ASTContext& ctx) : ctx_(ctx) {}

    std::string EmitStmt(clang::Stmt* s, int indent);
    std::string EmitExpr(clang::Expr* e);

private:
    clang::ASTContext& ctx_;

    static std::string Pad(int n) { return std::string(n * 2, ' '); }

    clang::Expr* Strip(clang::Expr* e) {
        return e ? e->IgnoreParenImpCasts() : nullptr;
    }
};

std::string JsEmitter::EmitExpr(clang::Expr* e) {
    e = Strip(e);
    if (!e) return "";
    if (auto* lit = llvm::dyn_cast<clang::IntegerLiteral>(e)) {
        return std::to_string(lit->getValue().getSExtValue());
    }
    if (auto* lit = llvm::dyn_cast<clang::FloatingLiteral>(e)) {
        llvm::SmallVector<char, 24> buf;
        lit->getValue().toString(buf, 10);
        return std::string(buf.begin(), buf.end());
    }
    if (auto* lit = llvm::dyn_cast<clang::StringLiteral>(e)) {
        return "\"" + lit->getString().str() + "\"";
    }
    if (auto* lit = llvm::dyn_cast<clang::CXXBoolLiteralExpr>(e))
        return lit->getValue() ? "true" : "false";
    if (auto* ref = llvm::dyn_cast<clang::DeclRefExpr>(e))
        return ref->getDecl()->getNameAsString();
    if (auto* op = llvm::dyn_cast<clang::BinaryOperator>(e)) {
        if (op->isAssignmentOp()) {
            return EmitExpr(op->getLHS()) + " = " + EmitExpr(op->getRHS());
        }
        return "(" + EmitExpr(op->getLHS()) + " " +
               op->getOpcodeStr().str() + " " + EmitExpr(op->getRHS()) + ")";
    }
    if (auto* op = llvm::dyn_cast<clang::UnaryOperator>(e)) {
        clang::Expr* sub = Strip(op->getSubExpr());
        if (op->isIncrementOp()) return EmitExpr(sub) + "++";
        if (op->isDecrementOp()) return EmitExpr(sub) + "--";
        return op->getOpcodeStr(op->getOpcode()).str() + EmitExpr(sub);
    }
    if (auto* call = llvm::dyn_cast<clang::CallExpr>(e)) {
        std::string out = EmitExpr(call->getCallee()) + "(";
        for (unsigned i = 0; i < call->getNumArgs(); ++i) {
            if (i) out += ", ";
            out += EmitExpr(call->getArg(i));
        }
        return out + ")";
    }
    if (auto* cond = llvm::dyn_cast<clang::ConditionalOperator>(e)) {
        return "(" + EmitExpr(cond->getCond()) + " ? " +
               EmitExpr(cond->getTrueExpr()) + " : " +
               EmitExpr(cond->getFalseExpr()) + ")";
    }
    if (auto* member = llvm::dyn_cast<clang::MemberExpr>(e)) {
        return EmitExpr(member->getBase()) + "." +
               member->getMemberDecl()->getNameAsString();
    }
    if (auto* cst = llvm::dyn_cast<clang::CStyleCastExpr>(e))
        return EmitExpr(cst->getSubExpr());
    if (auto* cst = llvm::dyn_cast<clang::CXXStaticCastExpr>(e))
        return EmitExpr(cst->getSubExpr());
    if (llvm::isa<clang::CXXConstructExpr>(e)) return "{}";
    if (auto* sub = llvm::dyn_cast<clang::ArraySubscriptExpr>(e))
        return EmitExpr(sub->getLHS()) + "[" + EmitExpr(sub->getRHS()) + "]";
    // fallback: spell the source text
    clang::SourceRange range = e->getSourceRange();
    auto& sm = ctx_.getSourceManager();
    clang::CharSourceRange cr = clang::CharSourceRange::getTokenRange(range);
    bool invalid = false;
    llvm::StringRef text =
        clang::Lexer::getSourceText(cr, sm, ctx_.getLangOpts(), &invalid);
    return invalid ? "/* unsupported expr */" : text.str();
}

std::string JsEmitter::EmitStmt(clang::Stmt* s, int indent) {
    if (!s) return "";
    std::string pad = Pad(indent);
    if (auto* body = llvm::dyn_cast<clang::CompoundStmt>(s)) {
        std::string out;
        for (clang::Stmt* child : body->children()) {
            std::string piece = EmitStmt(child, indent);
            if (!piece.empty()) out += piece;
        }
        return out;
    }
    if (auto* ret = llvm::dyn_cast<clang::ReturnStmt>(s)) {
        std::string v = ret->getRetValue() ? EmitExpr(ret->getRetValue()) : "";
        return pad + "return" + (v.empty() ? "" : " " + v) + ";\n";
    }
    if (auto* decl = llvm::dyn_cast<clang::DeclStmt>(s)) {
        std::string out;
        for (clang::Decl* d : decl->decls()) {
            if (auto* var = llvm::dyn_cast<clang::VarDecl>(d)) {
                out += pad + "let " + var->getNameAsString();
                if (var->getInit())
                    out += " = " + EmitExpr(var->getInit());
                out += ";\n";
            }
        }
        return out;
    }
    if (auto* iff = llvm::dyn_cast<clang::IfStmt>(s)) {
        std::string out = pad + "if (" + EmitExpr(iff->getCond()) + ") {\n" +
                          EmitStmt(iff->getThen(), indent + 1) + pad + "}";
        if (iff->getElse())
            out += " else {\n" + EmitStmt(iff->getElse(), indent + 1) + pad + "}";
        return out + "\n";
    }
    if (auto* whl = llvm::dyn_cast<clang::WhileStmt>(s)) {
        return pad + "while (" + EmitExpr(whl->getCond()) + ") {\n" +
               EmitStmt(whl->getBody(), indent + 1) + pad + "}\n";
    }
    if (auto* fr = llvm::dyn_cast<clang::ForStmt>(s)) {
        std::string init, cond, inc;
        if (auto* ds = llvm::dyn_cast_or_null<clang::DeclStmt>(fr->getInit())) {
            if (auto* var = llvm::dyn_cast<clang::VarDecl>(ds->getSingleDecl()))
                init = "let " + var->getNameAsString() +
                       (var->getInit() ? " = " + EmitExpr(var->getInit()) : "");
        } else if (fr->getInit())
            init = EmitExpr(llvm::cast<clang::Expr>(fr->getInit()));
        if (fr->getCond()) cond = EmitExpr(fr->getCond());
        if (fr->getInc()) inc = EmitExpr(llvm::cast<clang::Expr>(fr->getInc()));
        return pad + "for (" + init + "; " + cond + "; " + inc + ") {\n" +
               EmitStmt(fr->getBody(), indent + 1) + pad + "}\n";
    }
    if (llvm::isa<clang::BreakStmt>(s)) return pad + "break;\n";
    if (llvm::isa<clang::ContinueStmt>(s)) return pad + "continue;\n";
    if (auto* expr = llvm::dyn_cast<clang::Expr>(s)) {
        return pad + EmitExpr(expr) + ";\n";
    }
    return pad + "/* unsupported stmt */\n";
}

// ---------------------------------------------------------------------------
// AST collection: functions with translated bodies
// ---------------------------------------------------------------------------

struct JsFunction {
    std::string name;
    std::vector<std::string> params;
    std::string return_type;
    std::string body;  // translated JS
};

struct FileTranslation {
    std::string path;
    std::vector<JsFunction> functions;
    bool parsed = false;
};

class CollectVisitor
    : public clang::RecursiveASTVisitor<CollectVisitor> {
public:
    explicit CollectVisitor(clang::ASTContext& ctx, clang::SourceManager& sm)
        : ctx_(ctx), sm_(sm) {}

    bool VisitFunctionDecl(clang::FunctionDecl* decl) {
        if (!decl->hasBody()) return true;
        if (!sm_.isWrittenInMainFile(decl->getBeginLoc())) return true;
        if (decl->isImplicit()) return true;
        if (!decl->isThisDeclarationADefinition()) return true;
        JsFunction fn;
        fn.name = decl->getNameAsString();
        fn.return_type = decl->getReturnType().getAsString();
        for (clang::ParmVarDecl* p : decl->parameters())
            fn.params.push_back(p->getNameAsString());
        JsEmitter emitter(ctx_);
        fn.body = emitter.EmitStmt(decl->getBody(), 1);
        file_.functions.push_back(std::move(fn));
        return true;
    }

    FileTranslation file_;

private:
    clang::ASTContext& ctx_;
    clang::SourceManager& sm_;
};

class CollectConsumer : public clang::ASTConsumer {
public:
    explicit CollectConsumer(FileTranslation* out) : out_(out) {}
    void HandleTranslationUnit(clang::ASTContext& ctx) override {
        CollectVisitor visitor(ctx, ctx.getSourceManager());
        visitor.TraverseDecl(ctx.getTranslationUnitDecl());
        *out_ = visitor.file_;
        out_->parsed = true;
    }
private:
    FileTranslation* out_;
};

class CollectAction : public clang::ASTFrontendAction {
public:
    explicit CollectAction(FileTranslation* out) : out_(out) {}
    std::unique_ptr<clang::ASTConsumer> CreateASTConsumer(
        clang::CompilerInstance&, llvm::StringRef) override {
        return std::make_unique<CollectConsumer>(out_);
    }
private:
    FileTranslation* out_;
};

std::string JsTypeOf(const std::string& t) {
    if (t == "bool" || t == "_Bool") return "boolean";
    if (t == "std::string" || t == "string") return "string";
    if (t == "void") return "void";
    return "number";
}

std::string EmitJsFile(const FileTranslation& file) {
    std::ostringstream out;
    out << "// generated by ttjs from C++ (clang AST analysis)\n";
    out << "// source: " << file.path << "\n\n";
    for (const auto& fn : file.functions) {
        out << "/**";
        for (const auto& p : fn.params) out << " @param {*} " << p;
        out << " @returns {" << JsTypeOf(fn.return_type) << "} */\n";
        out << "function " << fn.name << "(";
        for (size_t i = 0; i < fn.params.size(); ++i) {
            if (i) out << ", ";
            out << fn.params[i];
        }
        out << ") {\n" << fn.body << "}\n";
        out << "exports." << fn.name << " = " << fn.name << ";\n\n";
    }
    return out.str();
}

// --- JS -> C++ through embedded V8 reflection -------------------------------

const char* kReflectPreamble = R"js(
function __ttjs_reflect() {
  const skip = new Set(["Object","Function","Array","Number","String","Boolean","Symbol","Math","JSON","Date","RegExp","Error","TypeError","RangeError","SyntaxError","ReferenceError","EvalError","URIError","Promise","Map","Set","WeakMap","WeakSet","Proxy","Reflect","parseInt","parseFloat","isNaN","isFinite","eval","globalThis","ArrayBuffer","DataView","Int8Array","Uint8Array","Int16Array","Uint16Array","Int32Array","Uint32Array","Float32Array","Float64Array","BigInt","BigInt64Array","BigUint64Array","print","escape","unescape","decodeURI","encodeURI","decodeURIComponent","encodeURIComponent","WeakRef","FinalizationRegistry","AggregateError","Intl","WebAssembly","Atomics","SharedArrayBuffer","SuppressedError","Uint8ClampedArray","Float16Array","Iterator","DisposableStack","AsyncDisposableStack","__ttjs_reflect"]);
  const out = [];
  for (const name of Object.getOwnPropertyNames(globalThis)) {
    const v = globalThis[name];
    if (typeof v === 'function' && !skip.has(name))
      out.push(JSON.stringify({name: name, arity: v.length}));
  }
  return out.join("\n");
}
)js";

std::string EmitCpp(const std::string& reflection_dump) {
    std::ostringstream out;
    out << "// generated by ttjs from JavaScript (V8 reflection)\n";
    out << "#include \"convert.h\"\n\n";
    std::istringstream in(reflection_dump);
    std::string line;
    while (std::getline(in, line)) {
        auto np = line.find("\"name\":\"");
        auto ap = line.find("\"arity\":");
        if (np == std::string::npos || ap == std::string::npos) continue;
        std::string name = line.substr(np + 8, line.find('"', np + 8) - np - 8);
        int arity = atoi(line.c_str() + ap + 8);
        out << "// js: " << name << "/" << arity << "\n";
        out << "v8::Local<v8::Value> js_" << name
            << "(v8::Isolate* isolate, v8::Local<v8::Context> ctx,\n"
               "        v8::Local<v8::Function> fn";
        for (int i = 0; i < arity; ++i) out << ", v8::Local<v8::Value> a" << i;
        out << ") {\n    v8::Local<v8::Value> argv[] = {";
        for (int i = 0; i < arity; ++i) {
            if (i) out << ", ";
            out << "a" << i;
        }
        out << "};\n    return fn->Call(ctx, ctx->Global(), " << arity
            << ", argv).FromMaybe<v8::Local<v8::Value>>({});\n}\n\n";
    }
    return out.str();
}

bool IsCppPath(const std::string& p) {
    auto dot = p.find_last_of('.');
    if (dot == std::string::npos) return false;
    std::string ext = p.substr(dot);
    return ext == ".cc" || ext == ".cpp" || ext == ".cxx" || ext == ".h" ||
           ext == ".hpp";
}

void Usage() {
    std::cerr <<
        "ttjs — bidirectional C++ <-> JavaScript translator\n"
        "  /Input <file>    .cc/.cpp/.h -> JS, .js -> C++\n"
        "  /Output <file>   output file ('-' for stdout)\n";
}

}  // namespace

int main(int argc, char** argv) {
    std::string input, output = "-";
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "/Input" && i + 1 < argc) input = argv[++i];
        else if (a == "/Output" && i + 1 < argc) output = argv[++i];
        else if (a == "/Help" || a == "--help") { Usage(); return 0; }
    }
    if (input.empty()) { Usage(); return 2; }

    std::string generated;
    if (IsCppPath(input)) {
        std::ifstream in(input, std::ios::binary);
        if (!in) { std::cerr << "error: cannot read " << input << "\n"; return 1; }
        std::string code((std::istreambuf_iterator<char>(in)),
                         std::istreambuf_iterator<char>());
        FileTranslation file;
        file.path = input;
        clang::tooling::runToolOnCodeWithArgs(
            std::make_unique<CollectAction>(&file), code,
            {"-std=c++20", "-w"}, input);
        generated = EmitJsFile(file);
    } else {
        std::ifstream in(input, std::ios::binary);
        if (!in) { std::cerr << "error: cannot read " << input << "\n"; return 1; }
        std::string user_js((std::istreambuf_iterator<char>(in)),
                            std::istreambuf_iterator<char>());
        std::string script = user_js + "\n" + kReflectPreamble +
                             "\n__ttjs_reflect();\n";
        int ok = 0;
        char* dump = ttjs_eval(script.c_str(), nullptr, &ok);
        std::string reflection = dump ? dump : "";
        if (dump) ttjs_free_string(dump);
        if (!ok) {
            std::cerr << "error: v8 execution failed: " << reflection << "\n";
            return 1;
        }
        generated = EmitCpp(reflection);
    }

    if (output == "-") std::cout << generated;
    else {
        std::ofstream out(output, std::ios::binary);
        out << generated;
        std::cerr << "written: " << output << "\n";
    }
    return 0;
}
