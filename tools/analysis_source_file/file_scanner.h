// file_scanner.h — input file reading + sibling-folder recursive scan.
#pragma once
#include "analysis_types.h"

namespace asf {

// Fills the FileSourceMap vector from options.inputs, expanding through
// sibling-folder recursion when options.recurse_folder is set. Honors
// scan_headers/scan_sources/max_files. Returns file count read.
size_t CollectInputFiles(const AnalysisOptions& options,
                         std::vector<FileSourceMap>* out,
                         std::string* error_out);

}  // namespace asf
