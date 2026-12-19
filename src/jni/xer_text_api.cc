#include "helper/string_utils.h"

#include "xer_jni_common.h"

namespace XER::Jni {

Json InvokeText(const std::string& op, const Json& in) {
    namespace S = XER::Helper::String;
    const std::string text = StringAt(in, "text");
    if (op == "normalize") return Success(S::NormalizeUtf8(text));
    if (op == "trim") return Success(S::TrimAsciiWhitespaceCopy(text));
    if (op == "lower") return Success(S::ToLowerAscii(text));
    if (op == "upper") return Success(S::ToUpperAscii(text));
    if (op == "canonicalToken") return Success(S::CanonicalizeToken(text));
    if (op == "default") return Success(S::DefaultString(text, StringAt(in, "fallback")));
    if (op == "keyValueLine") return Success(S::BuildKeyValueLine(StringAt(in, "key"), StringAt(in, "value")));
    if (op == "isBlank") return Success(S::IsBlank(text));
    if (op == "equalsIgnoreCase") return Success(S::EqualsIgnoreAsciiCase(text, StringAt(in, "other")));
    if (op == "startsWith") return Success(S::StartsWith(text, StringAt(in, "prefix")));
    if (op == "endsWith") return Success(S::EndsWith(text, StringAt(in, "suffix")));
    if (op == "split") return Success(StringsToJson(S::Split(text, StringAt(in, "delimiter", ",").empty() ? ',' : StringAt(in, "delimiter", ",")[0])));
    if (op == "splitLines") return Success(StringsToJson(S::SplitLines(text)));
    if (op == "join") return Success(S::Join(StringsFromJson(in["parts"]), StringAt(in, "separator")));
    if (op == "replaceAll") return Success(S::ReplaceAll(text, StringAt(in, "from"), StringAt(in, "to")));
    return Failure("unknown text operation: " + op);
}

}  // namespace XER::Jni
