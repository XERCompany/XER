// code_emit.h — pseudo-C++ emission grouped by category, function bodies
// normalized to { [Code] }.
#pragma once
#include "analysis_types.h"
#include <string>

namespace asf {

// Emits a pseudo-source view of one analyzed file: declarations grouped by
// category (namespaces, records, enums, typedefs, variables, functions) with
// every function body replaced by `{ [Code] }`.
std::string EmitCategorizedCode(const ResultAnalysisDataSource& result,
                                const AnalysisOptions& options);

}  // namespace asf
