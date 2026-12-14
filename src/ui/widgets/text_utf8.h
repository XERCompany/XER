#pragma once

// Shared UTF-8 cursor navigation for text-editing widgets. Extracted from
// four copy-pasted anonymous-namespace implementations (text_input,
// textarea, tags_input, scrub_number_field).

#include <cstddef>
#include <string_view>

namespace XER::UI::TextUtf8 {

inline bool IsContinuation(unsigned char byte) {
    return (byte & 0xC0u) == 0x80u;
}

inline std::size_t PreviousCodePoint(std::string_view text, std::size_t position) {
    if (position == 0) {
        return 0;
    }
    --position;
    while (position > 0 && IsContinuation(static_cast<unsigned char>(text[position]))) {
        --position;
    }
    return position;
}

inline std::size_t NextCodePoint(std::string_view text, std::size_t position) {
    if (position >= text.size()) {
        return text.size();
    }
    ++position;
    while (position < text.size() && IsContinuation(static_cast<unsigned char>(text[position]))) {
        ++position;
    }
    return position;
}

inline std::size_t Length(std::string_view text) {
    std::size_t count = 0;
    for (unsigned char byte : text) {
        if (!IsContinuation(byte)) {
            ++count;
        }
    }
    return count;
}

}  // namespace XER::UI::TextUtf8
