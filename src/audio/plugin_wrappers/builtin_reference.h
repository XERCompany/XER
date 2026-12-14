#pragma once

// Shared builtin-plugin reference normalization for plugin host interfaces
// (AU/VST3). Extracted from identical copies in au_host_interface.cc and
// vst3_host_interface.cc: strips the builtin:// or builtin: scheme prefix.

#include <string>

#include "helper/string_utils.h"

namespace XER::Audio::Plugin {

inline std::string NormalizeBuiltinReference(std::string reference) {
    reference = XER::Helper::String::ToLowerAscii(reference);
    constexpr const char* kBuiltinPrefix = "builtin://";
    if (reference.rfind(kBuiltinPrefix, 0) == 0) {
        reference.erase(0, std::char_traits<char>::length(kBuiltinPrefix));
    }
    constexpr const char* kBuiltinShortPrefix = "builtin:";
    if (reference.rfind(kBuiltinShortPrefix, 0) == 0) {
        reference.erase(0, std::char_traits<char>::length(kBuiltinShortPrefix));
    }
    return reference;
}

}  // namespace XER::Audio::Plugin
