// Native open/save pickers for the workspaces — thin UTF-8 adapter over
// src/content/opendialog (modern COM item dialogs with the legacy
// comdlg32 fallback inside the module). On non-Windows builds the
// module reports "unsupported", which maps to the "" cancel contract.
#include "file_dialogs.h"

#include "content/opendialog/opendialog.h"
#include "helper/path_utils.h"

namespace XER::VideoEditor::Ui2 {

namespace {

std::vector<XER::Content::OpenDialog::Filter> Convert(
    const std::vector<FileFilter>& filters) {
    std::vector<XER::Content::OpenDialog::Filter> out;
    out.reserve(filters.size());
    for (const FileFilter& f : filters) {
        out.push_back({f.name, f.patterns});
    }
    return out;
}

}  // namespace

std::string PickOpenFile(const std::string& title,
                         const std::vector<FileFilter>& filters) {
    namespace OD = XER::Content::OpenDialog;
    OD::Options options;
    options.title = title;
    options.filters = Convert(filters);
    const OD::Result result = OD::OpenFileRead(options);
    if (!result.confirmed || result.paths.empty()) return {};
    return XER::Helper::Path::NormalizeUtf8Path(result.paths.front());
}

std::string PickSaveFile(const std::string& title,
                         const std::vector<FileFilter>& filters,
                         const std::string& suggested_name,
                         const std::string& default_extension,
                         int* filter_index) {
    namespace OD = XER::Content::OpenDialog;
    OD::Options options;
    options.title = title;
    options.filters = Convert(filters);
    options.default_name = suggested_name;
    options.default_extension = default_extension;
    if (filter_index != nullptr && *filter_index >= 1) {
        options.default_filter_index = *filter_index;
    }
    const OD::Result result = OD::OpenFileWrite(options);
    if (!result.confirmed || result.paths.empty()) return {};
    if (filter_index != nullptr) {
        *filter_index = result.filter_index;
    }
    return XER::Helper::Path::NormalizeUtf8Path(result.paths.front());
}

}  // namespace XER::VideoEditor::Ui2
