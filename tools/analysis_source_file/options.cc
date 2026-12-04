#include "options.h"
#include <iostream>

namespace asf {

namespace {
std::vector<std::string> SplitList(const std::string& s) {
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
bool IsFlag(const std::string& a, const char* slash, const char* dash) {
    return a == slash || a == dash;
}
}  // namespace

void PrintUsage() {
    std::cout <<
        "analysis_source_file — clang C++ AST analyzer, JSON report\n"
        "\n"
        "usage: analysis_source_file /Input file1[,file2,...] [options]\n"
        "\n"
        "input selection:\n"
        "  /Input files            comma/semicolon-separated file list\n"
        "  /RevurceFolderFromFile  recursively scan folders sibling to inputs\n"
        "  /NoHeaders              folder scan skips .h/.hpp/...\n"
        "  /NoSources              folder scan skips .cc/.cpp/...\n"
        "  /MaxFiles N             cap the number of analyzed files\n"
        "\n"
        "clang configuration:\n"
        "  /Std c++17              language standard (default c++17)\n"
        "  /X c++|c                force language (default: by extension)\n"
        "  -I<path>                extra include directory (repeatable)\n"
        "  -D<name[=value]>        extra preprocessor define (repeatable)\n"
        "  /Arg <arg>              raw extra clang argument (repeatable)\n"
        "\n"
        "report content:\n"
        "  /SystemIncludes         include decls from included headers too\n"
        "  /NoIncludes             omit include list section\n"
        "  /NoDefines              omit #define section\n"
        "  /NoFunctions            omit function sections\n"
        "  /NoRecords              omit class/struct sections\n"
        "  /NoEnums                omit enum section\n"
        "  /NoTypedefs             omit typedef/using section\n"
        "  /NoVariables            omit global variable section\n"
        "  /NoNamespaces           omit namespace section\n"
        "  /NoStats                omit line statistics\n"
        "  /Summary                totals only, no per-file detail\n"
        "\n"
        "output:\n"
        "  /Output <file>          write JSON to file instead of stdout\n"
        "  /Compact                compact JSON (no indentation)\n"
        "  /Quiet                  suppress warnings on stderr\n"
        "  /EmitCode               emit categorized pseudo-C++ (bodies { [Code] })\n"
        "  /TTJS <file>            TranslationToJavascript: generate V8 API bindings\n"
        "  /TTJSModule <name>      module name for the generated V8 bindings\n"
        "  /Help                   this text\n";
}

bool ParseOptions(int argc, char** argv, AnalysisOptions* out,
                  std::string* error_out) {
    bool help = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto need_value = [&](const char* flag) -> std::string {
            if (i + 1 < argc) return argv[++i];
            if (error_out) *error_out = std::string("missing value for ") + flag;
            return "";
        };
        if (IsFlag(a, "/Input", "--input")) {
            for (auto& f : SplitList(need_value("/Input"))) out->inputs.push_back(f);
        } else if (a.rfind("/Input:", 0) == 0) {
            for (auto& f : SplitList(a.substr(7))) out->inputs.push_back(f);
        } else if (a == "/RevurceFolderFromFile" || a == "/RecurseFolderFromFile") {
            out->recurse_folder = true;
        } else if (a == "/NoHeaders") {
            out->scan_headers = false;
        } else if (a == "/NoSources") {
            out->scan_sources = false;
        } else if (a == "/MaxFiles") {
            out->max_files = static_cast<size_t>(std::stoul(need_value("/MaxFiles")));
        } else if (a == "/Std") {
            out->std_ver = need_value("/Std");
        } else if (a == "/X" || a == "/x") {
            out->language = need_value("/X");
        } else if (a.rfind("-I", 0) == 0 && a.size() > 2) {
            out->include_dirs.push_back(a.substr(2));
        } else if (a == "-I") {
            out->include_dirs.push_back(need_value("-I"));
        } else if (a.rfind("-D", 0) == 0 && a.size() > 2) {
            out->defines_flags.push_back(a.substr(2));
        } else if (a == "-D") {
            out->defines_flags.push_back(need_value("-D"));
        } else if (a == "/Arg") {
            out->extra_args.push_back(need_value("/Arg"));
        } else if (a == "/SystemIncludes") {
            out->system_includes = true;
        } else if (a == "/NoIncludes") {
            out->want_includes = false;
        } else if (a == "/NoDefines") {
            out->want_defines = false;
        } else if (a == "/NoFunctions") {
            out->want_functions = false;
        } else if (a == "/NoRecords") {
            out->want_records = false;
        } else if (a == "/NoEnums") {
            out->want_enums = false;
        } else if (a == "/NoTypedefs") {
            out->want_typedefs = false;
        } else if (a == "/NoVariables") {
            out->want_variables = false;
        } else if (a == "/NoNamespaces") {
            out->want_namespaces = false;
        } else if (a == "/NoStats") {
            out->want_stats = false;
        } else if (a == "/Summary") {
            out->summary_only = true;
        } else if (a == "/Output") {
            out->output_file = need_value("/Output");
        } else if (a == "/Compact") {
            out->compact_json = true;
        } else if (a == "/Quiet") {
            out->quiet = true;
        } else if (a == "/EmitCode") {
            out->emit_code = true;
        } else if (a == "/TTJS") {
            out->ttjs_out = need_value("/TTJS");
        } else if (a.rfind("/TTJS:", 0) == 0) {
            out->ttjs_out = a.substr(6);
        } else if (a == "/TTJSBuild") {
            out->ttjs_build_dir = need_value("/TTJSBuild");
        } else if (a == "/V8Include") {
            out->v8_include = need_value("/V8Include");
        } else if (a == "/V8Lib") {
            out->v8_lib = need_value("/V8Lib");
        } else if (a == "/TTJSModule") {
            out->ttjs_module = need_value("/TTJSModule");
        } else if (a == "/RunJS" || a == "/JS") {
            out->run_js_file = need_value("/RunJS");
        } else if (a == "/Help" || a == "--help" || a == "-h") {
            help = true;
        } else if (!a.empty() && a[0] != '/' && a[0] != '-') {
            out->inputs.push_back(a);
        } else {
            std::cerr << "warning: unknown argument: " << a << "\n";
        }
    }
    if (help) {
        PrintUsage();
        if (error_out) *error_out = "__help__";
        return false;
    }
    if (out->inputs.empty()) {
        if (error_out) *error_out = "no input files — use /Input file1[,file2,...]";
        return false;
    }
    return true;
}

}  // namespace asf
