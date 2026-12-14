#ifndef XER_UI_WIDGETS_TEXT_TRUNCATION_H
#define XER_UI_WIDGETS_TEXT_TRUNCATION_H

#include <string>

#include "rendering/renderer.h"

namespace XER::UI::Widgets {

// Middle truncation — the Apple HIG rule for file names and paths:
// "insert an ellipsis character in the middle of the name, preserving
// the beginning and the end… the parts most likely to be unique."
// End-truncation drops the extension, which is exactly the part people
// need. Binary-searches the largest head/tail split that fits.
inline std::string TruncateMiddle(Rendering::Renderer& renderer,
                                  const std::string& text, float max_width,
                                  const Rendering::TextStyle& style) {
    if (renderer.MeasureText(text, style).width <= max_width) return text;
    const std::string ellipsis = "\u2026";
    const float ew = renderer.MeasureText(ellipsis, style).width;
    if (ew >= max_width) return ellipsis;

    // Binary search over total kept characters. Byte-wise truncation
    // risks splitting UTF-8 sequences, so walk back to a sequence start.
    auto utf8_floor = [&](const std::string& s, std::size_t pos) {
        while (pos > 0 && (static_cast<unsigned char>(s[pos]) & 0xC0) == 0x80) {
            --pos;
        }
        return pos;
    };

    std::size_t lo = 1, hi = text.size(), best = 1;
    while (lo <= hi) {
        const std::size_t mid = (lo + hi) / 2;
        const std::size_t head = utf8_floor(text, (mid + 1) / 2);
        const std::size_t tail_start =
            utf8_floor(text, text.size() - mid / 2);
        if (head >= tail_start) {
            hi = mid - 1;
            continue;
        }
        const std::string candidate =
            text.substr(0, head) + ellipsis + text.substr(tail_start);
        if (renderer.MeasureText(candidate, style).width <= max_width) {
            best = mid;
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    const std::size_t head = utf8_floor(text, (best + 1) / 2);
    const std::size_t tail_start =
        utf8_floor(text, text.size() - best / 2);
    if (head >= tail_start) return ellipsis;
    return text.substr(0, head) + ellipsis + text.substr(tail_start);
}

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_TEXT_TRUNCATION_H
