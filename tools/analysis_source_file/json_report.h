// json_report.h — JSON emission for analysis results.
#pragma once
#include "analysis_types.h"
#include <string>

namespace asf {

// Serializes results into a JSON document (jsoncpp formatting rules from
// options: compact/pretty, summary_only). Returns the document text.
std::string BuildJsonReport(const std::vector<ResultAnalysisDataSource>& results,
                            const AnalysisOptions& options);

}  // namespace asf
