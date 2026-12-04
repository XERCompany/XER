// ttjs.h — Transfer system: TranslationToJavascript (ASF + V8).
//
// Consumes ASF analysis results (ResultAnalysisDataSource) and generates
// C++ binding code against the V8 API: one translation unit per analyzed
// module exposing every free function as a v8::FunctionTemplate and every
// record as a constructor template with prototype methods.
#pragma once
#include "../analysis_types.h"
#include <string>
#include <vector>

namespace asf::ttjs {

struct TtjsOptions {
    std::string module_name = "ASFModule";  // v8 object/template name
    std::string ns = "ttjs";                // generated C++ namespace
    bool wrap_classes = true;
    bool wrap_functions = true;
    bool opaque_records = false;  // expose records as opaque External holders
};

// Generates the V8 binding translation unit for the analyzed files.
std::string GenerateV8Bindings(
    const std::vector<ResultAnalysisDataSource>& results,
    const TtjsOptions& options);

}  // namespace asf::ttjs
