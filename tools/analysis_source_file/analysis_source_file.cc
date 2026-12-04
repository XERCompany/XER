// analysis_source_file — clang C++ API (libtooling/AST) source analyzer.
//
// Usage:
//   analysis_source_file /Input file1[,file2,...] [/RevurceFolderFromFile]
//                        [/Std c++17] [-I<path> ...]
//
// Reads every input into std::vector<FileSourceMap>, optionally expands the
// set by recursively scanning the folders sibling to each /Input file
// (/RevurceFolderFromFile), then runs the clang AST analysis and emits a
// JSON report (jsoncpp) built from std::vector<ResultAnalysisDataSource>:
//   - include count + include list per file
//   - functions inside every class / structure (per-record method list)
//   - #define names + values per file

#include <clang/AST/AST.h>
#include <clang/AST/ASTConsumer.h>
#include <clang/Frontend/CompilerInstance.h>
#include <clang/Frontend/FrontendAction.h>
#include <clang/Lex/PPCallbacks.h>
#include <clang/Lex/Preprocessor.h>
#include <clang/Tooling/CompilationDatabase.h>
#include <clang/Tooling/Tooling.h>
#include <json/json.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

// ---------------------------------------------------------------------------
// Input model: one source file slurped into memory before analysis.
struct FileSourceMap {
    std::string path;     // absolute path as analyzed
    std::string content;  // full file text
    bool from_folder_scan = false;  // added by /RevurceFolderFromFile
};

// ---------------------------------------------------------------------------
// Per-file analysis result.
struct FunctionInfo {
    std::string name;
    std::string return_type;
    bool is_method = false;
    std::string record_name;  // owning class/struct when is_method
};
struct RecordInfo {
    std::string name;
    std::string kind;  // "class" | "struct" | "union"
    std::vector<std::string> methods;
};
struct DefineInfo {
    std::string name;
    std::string value;
};
struct ResultAnalysisDataSource {
    std::string path;
    std::vector<std::string> includes;
    size_t include_count = 0;
    std::vector<RecordInfo> records;
    std::vector<FunctionInfo> free_functions;
    std::vector<DefineInfo> defines;
    size_t function_count = 0;   // all functions incl. methods
    size_t define_count = 0;
    bool parsed = false;
    std::string error;
};

// Shared accumulation state — clang callbacks are per-TU, so the action
// factory hands each TU a fresh result slot to fill.
struct AnalysisState {
    std::string path;
    ResultAnalysisDataSource result;
};

// Extend state with preprocessing scratch (kept out of the result struct).
struct AnalysisStateExt : AnalysisState {
    std::vector<std::string> pending_define_names;
};

// ---------------------------------------------------------------------------
// AST consumer: walk declarations, collect records + their methods and
// free functions of the main file.
class AnalysisASTConsumer : public clang::ASTConsumer {
public:
    explicit AnalysisASTConsumer(AnalysisStateExt* st) : st_(st) {}

    void HandleTranslationUnit(clang::ASTContext& ctx) override {
        const clang::SourceManager& sm = ctx.getSourceManager();
        clang::TranslationUnitDecl* tu = ctx.getTranslationUnitDecl();
        for (clang::Decl* d : tu->decls()) {
            // Only the analyzed file itself — transitively included system
            // headers would otherwise dominate the report.
            if (!sm.isWrittenInMainFile(d->getLocation())) continue;
            if (auto* rd = llvm::dyn_cast<clang::CXXRecordDecl>(d)) {
                if (!rd->isThisDeclarationADefinition()) continue;
                RecordInfo ri;
                ri.name = rd->getNameAsString();
                ri.kind = rd->isClass() ? "class"
                        : rd->isUnion() ? "union" : "struct";
                for (clang::CXXMethodDecl* m : rd->methods()) {
                    ri.methods.push_back(m->getQualifiedNameAsString());
                    ++st_->result.function_count;
                }
                st_->result.records.push_back(ri);
            } else if (auto* fd = llvm::dyn_cast<clang::FunctionDecl>(d)) {
                if (llvm::isa<clang::CXXMethodDecl>(fd)) continue;
                if (!fd->isThisDeclarationADefinition() && !fd->isThisDeclarationADefinition())
                    continue;
                FunctionInfo fi;
                fi.name = fd->getQualifiedNameAsString();
                fi.return_type = fd->getReturnType().getAsString();
                st_->result.free_functions.push_back(fi);
                ++st_->result.function_count;
            }
        }
        (void)sm;
        st_->result.parsed = true;
    }

private:
    AnalysisStateExt* st_;
};

class AnalysisFrontendAction : public clang::ASTFrontendAction {
public:
    explicit AnalysisFrontendAction(AnalysisStateExt* st) : st_(st) {}

    bool BeginSourceFileAction(clang::CompilerInstance& ci) override {
        auto* cb = new AnalysisPPCallbacksEx(st_, &ci.getSourceManager());
        ci.getPreprocessor().addPPCallbacks(std::unique_ptr<clang::PPCallbacks>(cb));
        return true;
    }

    std::unique_ptr<clang::ASTConsumer> CreateASTConsumer(
        clang::CompilerInstance&, llvm::StringRef) override {
        return std::make_unique<AnalysisASTConsumer>(st_);
    }

private:
    // PPCallbacks variant that also grabs define values through the
    // preprocessor's macro table at end of TU.
    class AnalysisPPCallbacksEx : public clang::PPCallbacks {
    public:
        AnalysisPPCallbacksEx(AnalysisStateExt* st, clang::SourceManager* sm)
            : st_(st), sm_(sm) {}
        void InclusionDirective(clang::SourceLocation hash_loc, const clang::Token&,
                                clang::StringRef file_name, bool is_angled,
                                clang::CharSourceRange, const clang::FileEntry*,
                                clang::StringRef, clang::StringRef,
                                const clang::Module*,
                                clang::SrcMgr::CharacteristicKind) override {
            if (sm_ && !sm_->isWrittenInMainFile(hash_loc)) return;
            st_->result.includes.push_back(
                is_angled ? "<" + file_name.str() + ">"
                          : "\"" + file_name.str() + "\"");
        }
        void MacroDefined(const clang::Token& macro_tok,
                          const clang::MacroDirective* md) override {
            const clang::IdentifierInfo* ii = macro_tok.getIdentifierInfo();
            if (!ii) return;
            if (sm_ && md) {
                const clang::MacroInfo* mi = md->getMacroInfo();
                if (mi && !sm_->isWrittenInMainFile(mi->getDefinitionLoc()))
                    return;
            }
            DefineInfo d{ii->getName().str(), ""};
            st_->result.defines.push_back(d);
        }
    private:
        AnalysisStateExt* st_;
        clang::SourceManager* sm_;
    };

    AnalysisStateExt* st_;
};

// ---------------------------------------------------------------------------
static std::vector<std::string> SplitList(const std::string& s) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) {
        if (c == ',' || c == ';') {
            if (!cur.empty()) out.push_back(cur);
            cur.clear();
        } else {
            cur += c;
        }
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

static bool IsSourceOrHeader(const fs::path& p) {
    const std::string e = p.extension().string();
    return e == ".cc" || e == ".cpp" || e == ".cxx" || e == ".c++" ||
           e == ".h" || e == ".hh" || e == ".hpp" || e == ".hxx";
}

static std::string ReadFile(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

int main(int argc, char** argv) {
    std::vector<std::string> inputs;
    std::vector<std::string> extra_flags;
    bool recurse_folder = false;
    std::string std_ver = "c++17";

    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "/Input" || a == "-Input" || a == "--input") {
            if (i + 1 < argc) {
                for (auto& f : SplitList(argv[++i]))
                    inputs.push_back(f);
            }
        } else if (a.rfind("/Input:", 0) == 0) {
            for (auto& f : SplitList(a.substr(7))) inputs.push_back(f);
        } else if (a == "/RevurceFolderFromFile" || a == "/RecurseFolderFromFile") {
            recurse_folder = true;
        } else if (a == "/Std" && i + 1 < argc) {
            std_ver = argv[++i];
        } else if (a.rfind("-I", 0) == 0) {
            extra_flags.push_back(a);
        } else if (!a.empty() && a[0] != '/' && a[0] != '-') {
            inputs.push_back(a);  // bare file argument
        }
    }

    if (inputs.empty()) {
        std::cerr << "usage: analysis_source_file /Input file1[,file2,...] "
                     "[/RevurceFolderFromFile] [-I<path>...]\n";
        return 2;
    }

    // 1. Read inputs into FileSourceMap vector.
    std::vector<FileSourceMap> files;
    std::error_code ec;
    for (const auto& in : inputs) {
        fs::path p = fs::absolute(in, ec);
        if (!fs::is_regular_file(p, ec)) {
            std::cerr << "warning: not a file: " << in << "\n";
            continue;
        }
        FileSourceMap m;
        m.path = p.string();
        m.content = ReadFile(p);
        files.push_back(std::move(m));
    }

    // 2. /RevurceFolderFromFile — scan sibling folders of the inputs.
    if (recurse_folder) {
        std::vector<fs::path> scan_roots;
        for (const auto& f : files) {
            fs::path dir = fs::path(f.path).parent_path();
            if (std::find(scan_roots.begin(), scan_roots.end(), dir) ==
                scan_roots.end())
                scan_roots.push_back(dir);
        }
        for (const auto& root : scan_roots) {
            for (const auto& de : fs::recursive_directory_iterator(root, ec)) {
                if (ec) break;
                if (!de.is_regular_file(ec)) continue;
                if (!IsSourceOrHeader(de.path())) continue;
                const std::string sp = de.path().string();
                bool dup = false;
                for (const auto& f : files)
                    if (f.path == sp) { dup = true; break; }
                if (dup) continue;
                FileSourceMap m;
                m.path = sp;
                m.content = ReadFile(de.path());
                m.from_folder_scan = true;
                files.push_back(std::move(m));
            }
        }
    }

    if (files.empty()) {
        std::cerr << "error: no readable input files\n";
        return 1;
    }

    // 3. Run clang analysis TU by TU. Using runToolOnCodeWithArgs keeps the
    //    in-memory content authoritative (matches the FileSourceMap model).
    std::vector<ResultAnalysisDataSource> results;
    for (const auto& f : files) {
        auto st = std::make_unique<AnalysisStateExt>();
        st->path = f.path;
        std::vector<std::string> args = {"-std=" + std_ver, "-fsyntax-only",
                                         "-x", "c++"};
        args.insert(args.end(), extra_flags.begin(), extra_flags.end());
        std::vector<std::string> args2;
        for (const auto& a : args) args2.push_back(a);
        bool ok = clang::tooling::runToolOnCodeWithArgs(
            std::make_unique<AnalysisFrontendAction>(st.get()), f.content,
            args2, f.path);
        (void)ok;
        // Fill define values post-hoc: clang's preprocessor macro table is
        // gone after the TU; names are still meaningful, values are filled
        // with a simple textual scan fallback for object-like defines.
        {
            std::istringstream in(f.content);
            std::string line;
            std::map<std::string, std::string> textvals;
            while (std::getline(in, line)) {
                if (line.rfind("#define", 0) == 0) {
                    std::istringstream ls(line.substr(7));
                    std::string name, rest;
                    ls >> name;
                    std::getline(ls, rest);
                    while (!rest.empty() && rest.front() == ' ')
                        rest.erase(rest.begin());
                    while (!rest.empty() && rest.back() == ' ')
                        rest.pop_back();
                    textvals[name] = rest;
                }
            }
            for (auto& d : st->result.defines) {
                auto it = textvals.find(d.name);
                if (it != textvals.end()) d.value = it->second;
            }
        }
        st->result.path = f.path;
        st->result.include_count = st->result.includes.size();
        st->result.define_count = st->result.defines.size();
        results.push_back(st->result);
    }

    // 4. JSON output.
    Json::Value root;
    root["tool"] = "analysis_source_file";
    root["file_count"] = static_cast<Json::UInt>(results.size());
    Json::Value jfiles(Json::arrayValue);
    size_t total_includes = 0, total_functions = 0, total_defines = 0;
    for (const auto& r : results) {
        Json::Value jf;
        jf["path"] = r.path;
        jf["parsed"] = r.parsed;
        jf["include_count"] = static_cast<Json::UInt>(r.include_count);
        Json::Value jinc(Json::arrayValue);
        for (const auto& i : r.includes) jinc.append(i);
        jf["includes"] = jinc;
        jf["function_count"] = static_cast<Json::UInt>(r.function_count);
        Json::Value jrecs(Json::arrayValue);
        for (const auto& rec : r.records) {
            Json::Value jr;
            jr["name"] = rec.name;
            jr["kind"] = rec.kind;
            jr["method_count"] = static_cast<Json::UInt>(rec.methods.size());
            Json::Value jm(Json::arrayValue);
            for (const auto& m : rec.methods) jm.append(m);
            jr["methods"] = jm;
            jrecs.append(jr);
        }
        jf["records"] = jrecs;
        Json::Value jfree(Json::arrayValue);
        for (const auto& ff : r.free_functions) {
            Json::Value jo;
            jo["name"] = ff.name;
            jo["return_type"] = ff.return_type;
            jfree.append(jo);
        }
        jf["free_functions"] = jfree;
        jf["define_count"] = static_cast<Json::UInt>(r.define_count);
        Json::Value jdefs(Json::arrayValue);
        for (const auto& d : r.defines) {
            Json::Value jd;
            jd["name"] = d.name;
            jd["value"] = d.value;
            jdefs.append(jd);
        }
        jf["defines"] = jdefs;
        jfiles.append(jf);
        total_includes += r.include_count;
        total_functions += r.function_count;
        total_defines += r.define_count;
    }
    root["files"] = jfiles;
    Json::Value totals;
    totals["includes"] = static_cast<Json::UInt>(total_includes);
    totals["functions"] = static_cast<Json::UInt>(total_functions);
    totals["defines"] = static_cast<Json::UInt>(total_defines);
    root["totals"] = totals;

    Json::StreamWriterBuilder wb;
    wb["indentation"] = "  ";
    std::cout << Json::writeString(wb, root) << "\n";
    return 0;
}
