// options.h — CLI parsing for analysis_source_file.
#pragma once
#include "analysis_types.h"

namespace asf {

// Parses argv into AnalysisOptions. Returns false and fills error_out on a
// hard usage error (no inputs). Prints help text when /Help is given.
bool ParseOptions(int argc, char** argv, AnalysisOptions* out,
                  std::string* error_out);
void PrintUsage();

}  // namespace asf
