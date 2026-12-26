// Native open/save pickers for the workspaces, UTF-8 in and out. Return
// "" when the user cancels or the platform has no picker.
#pragma once

#include <string>
#include <vector>

namespace XER::VideoEditor::Ui2 {

struct FileFilter {
    std::string name;       // "Images"
    std::string patterns;   // "*.png;*.jpg"
};

std::string PickOpenFile(const std::string& title,
                         const std::vector<FileFilter>& filters);
// `filter_index` (1-based) seeds and receives the chosen file type.
std::string PickSaveFile(const std::string& title,
                         const std::vector<FileFilter>& filters,
                         const std::string& suggested_name,
                         const std::string& default_extension,
                         int* filter_index = nullptr);

}  // namespace XER::VideoEditor::Ui2
