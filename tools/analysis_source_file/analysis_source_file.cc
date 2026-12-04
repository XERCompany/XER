// analysis_source_file — clang C++ API (libtooling/AST) source analyzer.
//
// Thin entry point: CLI parsing (options.cc), input collection
// (file_scanner.cc), clang analysis (ast_analysis.cc), JSON emission
// (json_report.cc). See PrintUsage() for the full parameter list.

#include "analysis_types.h"
#include "options.h"
#include "file_scanner.h"
#include "ast_analysis.h"
#include "json_report.h"
#include "code_emit.h"
#include "ttjs/ttjs.h"
#include "ttjs/ttjs_build.h"
#include "ttjs/v8_embed.h"

#include <fstream>
#include <iostream>

int main(int argc, char** argv) {
    asf::AnalysisOptions options;
    std::string error;
    if (!asf::ParseOptions(argc, argv, &options, &error)) {
        if (error != "__help__") {
            std::cerr << "error: " << error << "\n";
            asf::PrintUsage();
        }
        return error == "__help__" ? 0 : 2;
    }

    std::vector<asf::FileSourceMap> files;
    if (!asf::CollectInputFiles(options, &files, &error)) {
        std::cerr << "error: " << error << "\n";
        return 1;
    }

    std::vector<asf::ResultAnalysisDataSource> results(files.size());
    for (size_t i = 0; i < files.size(); ++i)
        asf::AnalyzeFile(files[i], options, &results[i]);

    if (options.emit_code) {
        for (const auto& r : results)
            std::cout << asf::EmitCategorizedCode(r, options) << "\n";
    }

    if (!options.ttjs_out.empty()) {
        asf::ttjs::TtjsOptions ttopt;
        ttopt.module_name = options.ttjs_module;
        const std::string bindings = asf::ttjs::GenerateV8Bindings(results, ttopt);
        if (options.ttjs_out == "-") {
            std::cout << bindings << "\n";
        } else {
            std::ofstream out(options.ttjs_out, std::ios::binary);
            out << bindings;
            if (!options.quiet)
                std::cerr << "ttjs bindings written: " << options.ttjs_out << "\n";
        }
    }

    if (!options.ttjs_build_dir.empty()) {
        asf::ttjs::TtjsBuildOptions bopt;
        bopt.module_name = options.ttjs_module;
        bopt.v8_include = options.v8_include;
        bopt.v8_lib = options.v8_lib;
        std::vector<std::string> srcs;
        for (const auto& f : files) srcs.push_back(f.path);
        std::string berr;
        if (!asf::ttjs::EmitV8HostProject(results, srcs, options.ttjs_build_dir,
                                          bopt, &berr)) {
            std::cerr << "ttjs build error: " << berr << "\n";
            return 1;
        }
        if (!options.quiet)
            std::cerr << "ttjs host project written: " << options.ttjs_build_dir
                      << " (run build.sh inside)\n";
    }

    const std::string json = asf::BuildJsonReport(results, options);

    if (!options.run_js_file.empty()) {
        std::ifstream in(options.run_js_file, std::ios::binary);
        if (!in) {
            std::cerr << "error: cannot read js script: " << options.run_js_file << "\n";
            return 1;
        }
        std::string script((std::istreambuf_iterator<char>(in)),
                           std::istreambuf_iterator<char>());
        int ok = 0;
        char* res = ttjs_eval(script.c_str(), json.c_str(), &ok);
        if (res && *res) std::cout << res << "\n";
        if (res) ttjs_free_string(res);
        if (!ok) {
            std::cerr << "js execution failed\n";
            return 1;
        }
    }
    if (!options.output_file.empty()) {
        std::ofstream out(options.output_file, std::ios::binary);
        out << json << "\n";
        if (!options.quiet)
            std::cerr << "written: " << options.output_file
                      << " (" << results.size() << " files)\n";
    } else {
        std::cout << json << "\n";
    }
    return 0;
}
