#include "ast_analysis.h"

#include <clang/AST/AST.h>
#include <clang/AST/ASTConsumer.h>
#include <clang/Frontend/CompilerInstance.h>
#include <clang/Frontend/FrontendAction.h>
#include <clang/Lex/PPCallbacks.h>
#include <clang/Lex/Preprocessor.h>
#include <clang/Tooling/Tooling.h>

#include <sstream>

namespace asf {
namespace {

// --------------------------------------------------------------------------
// Text-level statistics (independent of clang — cheap and always available).
void FillLineStats(const std::string& content, ResultAnalysisDataSource* r) {
    std::istringstream in(content);
    std::string line;
    bool in_block = false;
    while (std::getline(in, line)) {
        ++r->line_count;
        bool has_code = false;
        bool only_comment = false;
        size_t i = 0;
        const size_t n = line.size();
        while (i < n && (line[i] == ' ' || line[i] == '\t')) ++i;
        if (i >= n) continue;  // empty
        has_code = true;
        if (!in_block && line.compare(i, 2, "//") == 0) only_comment = true;
        if (!in_block && line.compare(i, 2, "/*") == 0) {
            only_comment = true;
            if (line.find("*/", i + 2) == std::string::npos) in_block = true;
        } else if (in_block) {
            only_comment = true;
            if (line.find("*/") != std::string::npos) in_block = false;
        }
        if (has_code) ++r->non_empty_lines;
        if (only_comment) ++r->comment_lines;
    }
}

// --------------------------------------------------------------------------
struct PPState {
    ResultAnalysisDataSource* result;
    clang::SourceManager* sm;
    const AnalysisOptions* options;
};

class AsfPPCallbacks : public clang::PPCallbacks {
public:
    explicit AsfPPCallbacks(PPState st) : st_(st) {}
    void InclusionDirective(clang::SourceLocation hash_loc, const clang::Token&,
                            clang::StringRef file_name, bool is_angled,
                            clang::CharSourceRange,
                            clang::OptionalFileEntryRef,
                            clang::StringRef, clang::StringRef,
                            const clang::Module*, bool,
                            clang::SrcMgr::CharacteristicKind) override {
        if (!st_.options->want_includes) return;
        if (!st_.options->system_includes && st_.sm &&
            !st_.sm->isWrittenInMainFile(hash_loc)) return;
        IncludeInfo ii;
        ii.name = file_name.str();
        ii.angled = is_angled;
        if (st_.sm) ii.line = st_.sm->getSpellingLineNumber(hash_loc);
        st_.result->includes.push_back(ii);
    }
    void MacroDefined(const clang::Token& macro_tok,
                      const clang::MacroDirective* md) override {
        if (!st_.options->want_defines) return;
        const clang::IdentifierInfo* ii = macro_tok.getIdentifierInfo();
        if (!ii || !md) return;
        const clang::MacroInfo* mi = md->getMacroInfo();
        if (!mi) return;
        if (!st_.options->system_includes && st_.sm &&
            !st_.sm->isWrittenInMainFile(mi->getDefinitionLoc())) return;
        DefineInfo d;
        d.name = ii->getName().str();
        d.function_like = mi->isFunctionLike();
        if (st_.sm)
            d.line = st_.sm->getSpellingLineNumber(mi->getDefinitionLoc());
        // macro body tokens → value text
        std::string body;
        bool first = true;
        for (const auto& tok : mi->tokens()) {
            if (!first) body += " ";
            first = false;
            body += st_.sm ? "" : "";
            body += clang::Lexer::getSpelling(tok, *st_.sm,
                        clang::LangOptions());
        }
        d.value = body;
        st_.result->defines.push_back(d);
    }
private:
    PPState st_;
};

// --------------------------------------------------------------------------
std::string AccessString(clang::AccessSpecifier as) {
    switch (as) {
        case clang::AS_public: return "public";
        case clang::AS_protected: return "protected";
        case clang::AS_private: return "private";
        default: return "";
    }
}

FunctionInfo FillFunction(const clang::FunctionDecl* fd, clang::ASTContext& ctx) {
    FunctionInfo fi;
    fi.name = fd->getQualifiedNameAsString();
    fi.return_type = fd->getReturnType().getAsString();
    fi.is_static = fd->isStatic() || fd->getStorageClass() == clang::SC_Static;
    fi.is_template = fd->getDescribedFunctionTemplate() != nullptr ||
                     fd->getTemplatedKind() !=
                         clang::FunctionDecl::TK_NonTemplate;
    for (const clang::ParmVarDecl* p : fd->parameters()) {
        ParamInfo pi;
        pi.name = p->getNameAsString();
        pi.type = p->getType().getAsString();
        fi.params.push_back(pi);
    }
    if (const auto* md = llvm::dyn_cast<clang::CXXMethodDecl>(fd)) {
        fi.is_method = true;
        fi.is_virtual = md->isVirtual();
        fi.is_const = md->isConst();
        fi.access = AccessString(md->getAccess());
        if (llvm::isa<clang::CXXConstructorDecl>(md)) {
            fi.is_constructor = true;
            fi.return_type.clear();
        }
        if (llvm::isa<clang::CXXDestructorDecl>(md)) {
            fi.is_destructor = true;
            fi.return_type.clear();
        }
        if (const clang::CXXRecordDecl* rd = md->getParent())
            fi.record_name = rd->getNameAsString();
    }
    const clang::SourceManager& sm = ctx.getSourceManager();
    fi.line = sm.getSpellingLineNumber(fd->getLocation());
    return fi;
}

class AsfASTConsumer : public clang::ASTConsumer {
public:
    AsfASTConsumer(ResultAnalysisDataSource* r, const AnalysisOptions* o)
        : r_(r), o_(o) {}

    void HandleTranslationUnit(clang::ASTContext& ctx) override {
        const clang::SourceManager& sm = ctx.getSourceManager();
        auto wanted = [&](const clang::Decl* d) {
            return o_->system_includes || sm.isWrittenInMainFile(d->getLocation());
        };
        clang::TranslationUnitDecl* tu = ctx.getTranslationUnitDecl();

        std::function<void(const clang::DeclContext*, unsigned)> walk;
        walk = [&](const clang::DeclContext* dc, unsigned depth) {
            for (clang::Decl* d : dc->decls()) {
                if (!wanted(d)) {
                    // still descend into namespaces defined in main file
                    if (const auto* nd = llvm::dyn_cast<clang::NamespaceDecl>(d)) {
                        if (wanted(d)) {}
                        else continue;
                    } else {
                        continue;
                    }
                }
                if (const auto* nd = llvm::dyn_cast<clang::NamespaceDecl>(d)) {
                    if (o_->want_namespaces && !nd->isAnonymousNamespace()) {
                        NamespaceInfo ni;
                        ni.name = nd->getQualifiedNameAsString();
                        ni.depth = depth;
                        ni.line = sm.getSpellingLineNumber(nd->getLocation());
                        r_->namespaces.push_back(ni);
                    }
                    walk(nd, depth + 1);
                    continue;
                }
                const clang::CXXRecordDecl* rd =
                    llvm::dyn_cast<clang::CXXRecordDecl>(d);
                bool from_template = false;
                if (!rd) {
                    // template <typename T> class X — the pattern lives
                    // inside the ClassTemplateDecl.
                    if (const auto* ctd =
                            llvm::dyn_cast<clang::ClassTemplateDecl>(d)) {
                        rd = llvm::dyn_cast<clang::CXXRecordDecl>(
                            ctd->getTemplatedDecl());
                        from_template = true;
                    }
                }
                if (rd) {
                    if (!rd->isThisDeclarationADefinition()) continue;
                    if (!o_->want_records) continue;
                    RecordInfo ri;
                    ri.name = rd->getQualifiedNameAsString();
                    ri.kind = rd->isClass() ? "class" : rd->isUnion() ? "union" : "struct";
                    ri.is_template = from_template ||
                                     rd->getDescribedTemplate() != nullptr ||
                                     rd->getTemplateSpecializationKind() !=
                                         clang::TSK_Undeclared;
                    ri.line = sm.getSpellingLineNumber(rd->getLocation());
                    for (const clang::CXXBaseSpecifier& b : rd->bases()) {
                        ri.base_classes.push_back(b.getType().getAsString());
                    }
                    if (ri.is_template) ++r_->template_count;
                    for (clang::Decl* sub : rd->decls()) {
                        if (auto* m = llvm::dyn_cast<clang::CXXMethodDecl>(sub)) {
                            if (o_->want_functions) {
                                FunctionInfo fi = FillFunction(m, ctx);
                                ri.methods.push_back(fi);
                                ++r_->method_count;
                                ++r_->function_count;
                            }
                        } else if (auto* fld = llvm::dyn_cast<clang::FieldDecl>(sub)) {
                            ri.fields.push_back(fld->getType().getAsString() + " " +
                                                fld->getNameAsString());
                        }
                    }
                    r_->records.push_back(ri);
                    continue;
                }
                if (const auto* fd = llvm::dyn_cast<clang::FunctionDecl>(d)) {
                    if (!o_->want_functions || llvm::isa<clang::CXXMethodDecl>(fd))
                        continue;
                    if (!fd->isThisDeclarationADefinition()) {
                        // keep declarations too — count them as declared API
                    }
                    if (fd->getDescribedFunctionTemplate()) ++r_->template_count;
                    r_->free_functions.push_back(FillFunction(fd, ctx));
                    ++r_->function_count;
                    continue;
                }
                if (const auto* ed = llvm::dyn_cast<clang::EnumDecl>(d)) {
                    if (!o_->want_enums || !ed->isThisDeclarationADefinition()) continue;
                    EnumInfo ei;
                    ei.name = ed->getQualifiedNameAsString();
                    ei.scoped = ed->isScoped();
                    ei.line = sm.getSpellingLineNumber(ed->getLocation());
                    for (clang::EnumConstantDecl* c : ed->enumerators()) {
                        std::string val;
                        if (c->getInitExpr()) {
                            val = std::to_string(
                                static_cast<long long>(c->getInitVal().getExtValue()));
                        }
                        ei.values.push_back({c->getNameAsString(), val});
                    }
                    r_->enums.push_back(ei);
                    continue;
                }
                if (const auto* td = llvm::dyn_cast<clang::TypedefNameDecl>(d)) {
                    if (!o_->want_typedefs) continue;
                    TypedefInfo ti;
                    ti.name = td->getQualifiedNameAsString();
                    ti.underlying = td->getUnderlyingType().getAsString();
                    ti.is_using = llvm::isa<clang::TypeAliasDecl>(td);
                    ti.line = sm.getSpellingLineNumber(td->getLocation());
                    r_->typedefs.push_back(ti);
                    continue;
                }
                if (const auto* vd = llvm::dyn_cast<clang::VarDecl>(d)) {
                    if (!o_->want_variables) continue;
                    if (llvm::isa<clang::ParmVarDecl>(vd)) continue;
                    VariableInfo vi;
                    vi.name = vd->getQualifiedNameAsString();
                    vi.type = vd->getType().getAsString();
                    vi.is_static = vd->getStorageClass() == clang::SC_Static;
                    vi.is_constexpr = vd->isConstexpr();
                    vi.line = sm.getSpellingLineNumber(vd->getLocation());
                    r_->variables.push_back(vi);
                    continue;
                }
            }
        };
        walk(tu, 0);
        r_->parsed = true;
    }

private:
    ResultAnalysisDataSource* r_;
    const AnalysisOptions* o_;
};

class AsfFrontendAction : public clang::ASTFrontendAction {
public:
    AsfFrontendAction(ResultAnalysisDataSource* r, const AnalysisOptions* o)
        : r_(r), o_(o) {}
    bool BeginSourceFileAction(clang::CompilerInstance& ci) override {
        PPState st{r_, &ci.getSourceManager(), o_};
        ci.getPreprocessor().addPPCallbacks(
            std::unique_ptr<clang::PPCallbacks>(new AsfPPCallbacks(st)));
        return true;
    }
    std::unique_ptr<clang::ASTConsumer> CreateASTConsumer(
        clang::CompilerInstance&, llvm::StringRef) override {
        return std::make_unique<AsfASTConsumer>(r_, o_);
    }
private:
    ResultAnalysisDataSource* r_;
    const AnalysisOptions* o_;
};

bool LooksLikeC(const std::string& path) {
    const size_t dot = path.rfind('.');
    if (dot == std::string::npos) return false;
    const std::string ext = path.substr(dot);
    return ext == ".c";
}

}  // namespace

bool AnalyzeFile(const FileSourceMap& file, const AnalysisOptions& options,
                 ResultAnalysisDataSource* result) {
    result->path = file.path;
    if (options.want_stats) FillLineStats(file.content, result);

    std::vector<std::string> args;
    const bool is_c = options.language.empty() ? LooksLikeC(file.path)
                                               : options.language == "c";
    args.push_back("-std=" + (is_c ? std::string("c11") : options.std_ver));
    args.push_back("-fsyntax-only");
    args.push_back("-x");
    args.push_back(is_c ? "c" : "c++");
    for (const auto& inc : options.include_dirs) args.push_back("-I" + inc);
    for (const auto& d : options.defines_flags) args.push_back("-D" + d);
    for (const auto& a : options.extra_args) args.push_back(a);

    clang::tooling::runToolOnCodeWithArgs(
        std::make_unique<AsfFrontendAction>(result, &options), file.content,
        args, file.path);

    result->include_count = result->includes.size();
    result->define_count = result->defines.size();
    result->record_count = result->records.size();
    result->enum_count = result->enums.size();
    result->typedef_count = result->typedefs.size();
    result->variable_count = result->variables.size();
    result->namespace_count = result->namespaces.size();
    return result->parsed;
}

}  // namespace asf
