// analysis_types.h — shared data model for analysis_source_file.
#pragma once
#include <string>
#include <vector>
#include <cstddef>

namespace asf {

// One source file slurped into memory before analysis.
struct FileSourceMap {
    std::string path;
    std::string content;
    bool from_folder_scan = false;
};

struct IncludeInfo {
    std::string name;       // as written, without <> or ""
    bool angled = false;    // <x> vs "x"
    unsigned line = 0;
};

struct DefineInfo {
    std::string name;
    std::string value;
    bool function_like = false;  // #define F(x) ...
    unsigned line = 0;
};

struct ParamInfo {
    std::string name;
    std::string type;
};

struct FunctionInfo {
    std::string name;          // qualified
    std::string return_type;
    std::vector<ParamInfo> params;
    bool is_method = false;
    bool is_static = false;
    bool is_virtual = false;
    bool is_const = false;
    bool is_template = false;
    bool is_constructor = false;
    bool is_destructor = false;
    std::string access;        // public/protected/private for methods
    std::string record_name;
    unsigned line = 0;
};

struct RecordInfo {
    std::string name;
    std::string kind;          // class | struct | union
    std::vector<FunctionInfo> methods;
    std::vector<std::string> fields;      // "type name"
    std::vector<std::string> base_classes;
    bool is_template = false;
    unsigned line = 0;
};

struct EnumInfo {
    std::string name;
    bool scoped = false;       // enum class
    std::vector<std::pair<std::string, std::string>> values;  // name, value-if-written
    unsigned line = 0;
};

struct TypedefInfo {
    std::string name;
    std::string underlying;
    bool is_using = false;     // using X = Y vs typedef Y X
    unsigned line = 0;
};

struct VariableInfo {
    std::string name;
    std::string type;
    bool is_static = false;
    bool is_constexpr = false;
    unsigned line = 0;
};

struct NamespaceInfo {
    std::string name;
    unsigned depth = 0;
    unsigned line = 0;
};

struct ResultAnalysisDataSource {
    std::string path;
    bool parsed = false;
    std::string error;

    std::vector<IncludeInfo> includes;
    std::vector<DefineInfo> defines;
    std::vector<RecordInfo> records;
    std::vector<FunctionInfo> free_functions;
    std::vector<EnumInfo> enums;
    std::vector<TypedefInfo> typedefs;
    std::vector<VariableInfo> variables;
    std::vector<NamespaceInfo> namespaces;

    size_t include_count = 0;
    size_t define_count = 0;
    size_t function_count = 0;    // free + methods
    size_t method_count = 0;
    size_t record_count = 0;
    size_t enum_count = 0;
    size_t typedef_count = 0;
    size_t variable_count = 0;
    size_t namespace_count = 0;
    size_t template_count = 0;

    // text-level stats
    size_t line_count = 0;
    size_t non_empty_lines = 0;
    size_t comment_lines = 0;
};

struct AnalysisOptions {
    std::vector<std::string> inputs;
    std::vector<std::string> include_dirs;    // -I
    std::vector<std::string> defines_flags;   // -D
    std::vector<std::string> extra_args;
    bool recurse_folder = false;
    bool system_includes = false;   // report decls outside the main file too
    bool compact_json = false;
    bool summary_only = false;
    bool quiet = false;
    bool scan_headers = true;
    bool scan_sources = true;
    size_t max_files = 0;           // 0 = unlimited
    std::string std_ver = "c++17";
    std::string language;           // "" = auto by extension; else c++|c
    std::string output_file;        // "" = stdout
    bool emit_code = false;         // /EmitCode — categorized pseudo-C++ view
    std::string ttjs_out;           // /TTJS <file> — generate V8 bindings
    std::string ttjs_module = "ASFModule";  // /TTJSModule <name>
    std::string run_js_file;               // /RunJS <script.js> — execute in embedded V8
    std::string ttjs_build_dir;     // /TTJSBuild <dir> — emit full v8 host project
    std::string v8_include;         // /V8Include <path>
    std::string v8_lib;             // /V8Lib <path-to-libv8_monolith.a>
    // section toggles
    bool want_includes = true;
    bool want_defines = true;
    bool want_functions = true;
    bool want_records = true;
    bool want_enums = true;
    bool want_typedefs = true;
    bool want_variables = true;
    bool want_namespaces = true;
    bool want_stats = true;
};

}  // namespace asf
