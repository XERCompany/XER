// ast_analysis.h — clang AST + preprocessor analysis of one translation unit.
#pragma once
#include "analysis_types.h"

namespace asf {

// Runs clang on the file content (in-memory) and fills the result struct.
// Honors section toggles + system_includes in options. Returns parsed flag.
bool AnalyzeFile(const FileSourceMap& file, const AnalysisOptions& options,
                 ResultAnalysisDataSource* result);

}  // namespace asf
