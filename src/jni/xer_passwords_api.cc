#include "content/passwordgen/password_generator.h"
#include <cstddef>

#include "xer_jni_common.h"

namespace XER::Jni {

Json InvokePasswordsFallback(const std::string& op, const Json&) {
    using XER::Content::PasswordGen::PasswordGenerator;
    using XER::Content::PasswordGen::Policy;
    if (op == "generate") {
        Policy policy;
        return Success(PasswordGenerator::Generate(policy).password);
    }
    if (op == "generateWithPolicy") {
        return Failure("use generate with length/lower/upper/digits/symbols fields");
    }
    if (op == "presets") {
        Json presets = Json::MakeArray();
        for (const auto& preset : PasswordGenerator::Presets()) {
            Json p = Json::MakeObject();
            p["name"] = preset.name;
            p["length"] = static_cast<uint64_t>(preset.policy.length);
            p["lower"] = preset.policy.use_lower;
            p["upper"] = preset.policy.use_upper;
            p["digits"] = preset.policy.use_digits;
            p["symbols"] = preset.policy.use_symbols;
            presets.Push(std::move(p));
        }
        return Success(presets);
    }
    if (op == "strength") {
        return Failure("strength requires password field");
    }
    return Failure("unknown passwords operation: " + op);
}

Json InvokePasswords(const std::string& op, const Json& in) {
    using XER::Content::PasswordGen::PasswordGenerator;
    using XER::Content::PasswordGen::Policy;
    if (op == "generate") {
        Policy policy;
        policy.length = static_cast<std::size_t>(NumberAt(in, "length", 20));
        policy.use_lower = BoolAt(in, "lower", true);
        policy.use_upper = BoolAt(in, "upper", true);
        policy.use_digits = BoolAt(in, "digits", true);
        policy.use_symbols = BoolAt(in, "symbols", true);
        policy.exclude_ambiguous = BoolAt(in, "excludeAmbiguous", true);
        policy.guaranteed_classes = BoolAt(in, "guaranteedClasses", true);
        policy.custom_symbols = StringAt(in, "customSymbols");
        const auto result = PasswordGenerator::Generate(policy);
        if (!result.ok) return Failure(result.error);
        return Success(result.password);
    }
    if (op == "strength") {
        return Success(PasswordGenerator::IsStrongEnough(StringAt(in, "password"), static_cast<std::size_t>(NumberAt(in, "minLength", 12))));
    }
    return InvokePasswordsFallback(op, in);
}

}  // namespace XER::Jni
