#include "helper/file_diff.h"

#include "xer_jni_common.h"

namespace XER::Jni {

Json InvokeDiff(const std::string& op, const Json& in) {
    if (op != "text") return Failure("unknown diff operation: " + op);
    XER::Helper::FileDiff diff(StringAt(in, "before"), StringAt(in, "after"));
    const auto& result = diff.returnDiffFile();
    Json out = Json::MakeObject();
    out["equal"] = result.equal;
    out["addedCount"] = static_cast<uint64_t>(result.added_count);
    out["removedCount"] = static_cast<uint64_t>(result.removed_count);
    out["addedLines"] = StringsToJson(result.added_lines);
    out["removedLines"] = StringsToJson(result.removed_lines);
    Json operations = Json::MakeArray();
    for (const auto& operation : result.operations) {
        Json item = Json::MakeObject();
        item["type"] = operation.type == XER::Helper::FileDiffOperationType::Added ? "added" : "removed";
        item["line"] = operation.line;
        operations.Push(std::move(item));
    }
    out["operations"] = operations;
    return Success(out);
}

}  // namespace XER::Jni
