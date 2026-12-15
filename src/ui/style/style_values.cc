#include "style/style_values.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdlib>
#include <string>

#include "content/css/computed_style.h"

namespace XER::UI::CSS {
namespace {

std::string_view Trim(std::string_view s) {
    while (!s.empty() &&
           std::isspace(static_cast<unsigned char>(s.front())))
        s.remove_prefix(1);
    while (!s.empty() &&
           std::isspace(static_cast<unsigned char>(s.back())))
        s.remove_suffix(1);
    return s;
}

int HexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

struct NamedColor {
    std::string_view name;
    Theme::Color color;
};

constexpr NamedColor kNamed[] = {
    {"transparent", {0.0f, 0.0f, 0.0f, 0.0f}},
    {"black", {0.0f, 0.0f, 0.0f, 1.0f}},
    {"white", {1.0f, 1.0f, 1.0f, 1.0f}},
    {"red", {1.0f, 0.0f, 0.0f, 1.0f}},
    {"green", {0.0f, 0.5f, 0.0f, 1.0f}},
    {"lime", {0.0f, 1.0f, 0.0f, 1.0f}},
    {"blue", {0.0f, 0.0f, 1.0f, 1.0f}},
    {"yellow", {1.0f, 1.0f, 0.0f, 1.0f}},
    {"orange", {1.0f, 0.647f, 0.0f, 1.0f}},
    {"purple", {0.5f, 0.0f, 0.5f, 1.0f}},
    {"magenta", {1.0f, 0.0f, 1.0f, 1.0f}},
    {"cyan", {0.0f, 1.0f, 1.0f, 1.0f}},
    {"pink", {1.0f, 0.753f, 0.796f, 1.0f}},
    {"brown", {0.647f, 0.165f, 0.165f, 1.0f}},
    {"gray", {0.5f, 0.5f, 0.5f, 1.0f}},
    {"grey", {0.5f, 0.5f, 0.5f, 1.0f}},
    {"silver", {0.753f, 0.753f, 0.753f, 1.0f}},
    {"navy", {0.0f, 0.0f, 0.5f, 1.0f}},
    {"teal", {0.0f, 0.5f, 0.5f, 1.0f}},
    {"olive", {0.5f, 0.5f, 0.0f, 1.0f}},
    {"maroon", {0.5f, 0.0f, 0.0f, 1.0f}},
};

}  // namespace

std::optional<Theme::Color> ParseColor(std::string_view value) {
    value = Trim(value);
    if (value.empty()) return std::nullopt;

    if (value.front() == '#') {
        value.remove_prefix(1);
        auto hex = [&](std::size_t i) {
            return static_cast<float>(HexDigit(value[i]) * 16 +
                                      HexDigit(value[i + 1])) /
                   255.0f;
        };
        auto short_hex = [&](std::size_t i) {
            const int d = HexDigit(value[i]);
            return static_cast<float>(d * 16 + d) / 255.0f;
        };
        const auto n = value.size();
        for (char c : value)
            if (HexDigit(c) < 0) return std::nullopt;
        if (n == 6 || n == 8) {
            Theme::Color c{hex(0), hex(2), hex(4), 1.0f};
            if (n == 8) c.a = hex(6);
            return c;
        }
        if (n == 3 || n == 4) {
            Theme::Color c{short_hex(0), short_hex(1), short_hex(2),
                           1.0f};
            if (n == 4) c.a = short_hex(3);
            return c;
        }
        return std::nullopt;
    }

    // rgb(r, g, b[, a]) / rgba(r, g, b, a)
    if (value.starts_with("rgb")) {
        const auto open = value.find('(');
        const auto close = value.rfind(')');
        if (open == std::string_view::npos ||
            close == std::string_view::npos || close <= open)
            return std::nullopt;
        std::string inner{value.substr(open + 1, close - open - 1)};
        std::replace(inner.begin(), inner.end(), ',', ' ');
        float parts[4] = {0, 0, 0, 1.0f};
        int count = 0;
        const char* p = inner.c_str();
        char* end = nullptr;
        while (count < 4) {
            const float v = std::strtof(p, &end);
            if (end == p) break;
            parts[count++] = v;
            p = end;
        }
        if (count < 3) return std::nullopt;
        return Theme::Color{parts[0] / 255.0f, parts[1] / 255.0f,
                            parts[2] / 255.0f, parts[3]};
    }

    for (const auto& nc : kNamed)
        if (value == nc.name) return nc.color;
    return std::nullopt;
}

std::optional<float> ParseLength(std::string_view value,
                                 float em_base) {
    value = Trim(value);
    if (value.empty()) return std::nullopt;
    float scale = 1.0f;
    if (value.ends_with("px")) {
        value.remove_suffix(2);
    } else if (value.ends_with("pt")) {
        value.remove_suffix(2);
        scale = 96.0f / 72.0f;
    } else if (value.ends_with("rem")) {
        value.remove_suffix(3);
        scale = em_base;
    } else if (value.ends_with("em")) {
        value.remove_suffix(2);
        scale = em_base;
    }
    value = Trim(value);
    if (value.empty()) return std::nullopt;
    float out = 0.0f;
    const auto [ptr, ec] = std::from_chars(
        value.data(), value.data() + value.size(), out);
    if (ec != std::errc{} || ptr != value.data() + value.size())
        return std::nullopt;
    return out * scale;
}

void ApplyComputedToTokens(const Content::CSS::ComputedStyle& style,
                           Theme::Tokens* tokens) {
    if (!tokens) return;
    auto color = [&](std::string_view prop, Theme::Color* dst) {
        if (const std::string* v = style.Get(std::string(prop)))
            if (auto c = ParseColor(*v)) *dst = *c;
    };
    auto len = [&](std::string_view prop, float* dst) {
        if (const std::string* v = style.Get(std::string(prop)))
            if (auto l = ParseLength(*v, tokens->font_body))
                *dst = *l;
    };
    color("background-color", &tokens->background);
    color("color", &tokens->foreground);
    color("foreground", &tokens->foreground);
    color("surface", &tokens->surface);
    color("muted", &tokens->muted);
    color("panel", &tokens->panel);
    color("border-color", &tokens->border);
    color("accent-color", &tokens->accent);
    color("accent-foreground", &tokens->accent_foreground);
    color("focus-ring-color", &tokens->ring);
    color("ring", &tokens->ring);
    color("secondary", &tokens->secondary);
    color("hover", &tokens->hover);
    color("danger-color", &tokens->danger);
    color("danger-foreground", &tokens->danger_foreground);
    color("input", &tokens->input);
    color("pressed", &tokens->pressed);
    color("disabled", &tokens->disabled);
    color("selection", &tokens->selection);
    len("radius", &tokens->radius_medium);
    len("border-radius", &tokens->radius_medium);
    len("radius-small", &tokens->radius_small);
    len("radius-large", &tokens->radius_large);
    len("spacing-small", &tokens->spacing_small);
    len("spacing-medium", &tokens->spacing_medium);
    len("spacing-large", &tokens->spacing_large);
    len("font-size", &tokens->font_body);
    len("font-body", &tokens->font_body);
    len("font-small", &tokens->font_small);
    len("font-title", &tokens->font_title);
}

void ApplyCssTextOverrides(const Content::CSS::ComputedStyle& style,
                           Rendering::TextStyle* text_style) {
    if (text_style == nullptr) return;
    const auto css = ReadCssVisuals(style);
    if (css.text) text_style->color = *css.text;
    if (css.font_size) text_style->size = *css.font_size;
    if (css.font_weight) text_style->weight = *css.font_weight;
    if (css.font_family) text_style->family = *css.font_family;
    if (css.text_decoration) {
        text_style->underline = (*css.text_decoration & 1) != 0;
        text_style->strikethrough = (*css.text_decoration & 2) != 0;
    }
    if (css.italic) text_style->italic = *css.italic;
    if (css.letter_spacing) text_style->letter_spacing = *css.letter_spacing;
}

std::string ApplyTextTransform(std::string_view text, int transform) {
    if (transform <= 0 || text.empty()) return std::string(text);
    std::string out(text);
    if (transform == 1) {
        for (char& c : out) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    } else if (transform == 2) {
        for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    } else {
        // capitalize: first letter of each whitespace-delimited word.
        bool word_start = true;
        for (char& c : out) {
            const unsigned char u = static_cast<unsigned char>(c);
            if (std::isspace(u)) {
                word_start = true;
            } else if (word_start) {
                c = static_cast<char>(std::toupper(u));
                word_start = false;
            }
        }
    }
    return out;
}

CssVisualOverrides
ReadCssVisuals(const Content::CSS::ComputedStyle& style) {
    CssVisualOverrides out;
    if (const std::string* v = style.Get("background-color")) {
        if (const auto c = ParseColor(*v)) out.fill = *c;
    }
    if (const std::string* v = style.Get("border-color")) {
        if (const auto c = ParseColor(*v)) out.stroke = *c;
    }
    if (const std::string* v = style.Get("color")) {
        if (const auto c = ParseColor(*v)) out.text = *c;
    }
    if (const std::string* v = style.Get("border-radius")) {
        if (const auto l = ParseLength(*v)) out.radius = *l;
    }
    if (const std::string* v = style.Get("border-width")) {
        if (const auto l = ParseLength(*v)) out.stroke_width = *l;
    }
    if (const std::string* v = style.Get("font-size")) {
        if (const auto l = ParseLength(*v)) out.font_size = *l;
    }
    if (const std::string* v = style.Get("padding")) {
        if (const auto l = ParseLength(*v)) out.padding = *l;
    }
    if (const std::string* v = style.Get("text-align")) {
        if (*v == "center") out.text_align = 1;
        else if (*v == "right" || *v == "end") out.text_align = 2;
        else out.text_align = 0;  // left/start/justify — default flow
    }
    if (const std::string* v = style.Get("text-transform")) {
        if (*v == "uppercase") out.text_transform = 1;
        else if (*v == "lowercase") out.text_transform = 2;
        else if (*v == "capitalize") out.text_transform = 3;
        else out.text_transform = 0;
    }
    if (const std::string* v = style.Get("letter-spacing")) {
        // "normal" is zero spacing; lengths parse through the usual path.
        if (*v == "normal") out.letter_spacing = 0.0f;
        else if (const auto l = ParseLength(*v)) out.letter_spacing = *l;
    }
    if (const std::string* v = style.Get("cursor")) {
        if (*v == "pointer") out.cursor = 1;
        else if (*v == "text") out.cursor = 2;
        else if (*v == "grab") out.cursor = 3;
        else if (*v == "move") out.cursor = 4;
        else if (*v == "not-allowed") out.cursor = 5;
        else if (*v == "crosshair") out.cursor = 6;
        else if (*v == "ew-resize" || *v == "col-resize") out.cursor = 7;
        else if (*v == "ns-resize" || *v == "row-resize") out.cursor = 8;
        else out.cursor = 0;
    }
    if (const std::string* v = style.Get("outline-color")) {
        if (const auto c = ParseColor(*v)) out.outline_color = *c;
    }
    if (const std::string* v = style.Get("outline-width")) {
        if (const auto l = ParseLength(*v)) out.outline_width = *l;
    }
    if (const std::string* v = style.Get("box-shadow")) {
        if (*v != "none") {
            // Tokenize respecting parens so rgba(...) survives as one
            // token; first comma-separated shadow only.
            // Comma at paren depth zero ends the first shadow - rgba()
            // commas must not cut inside the color.
            std::size_t cut = v->size();
            int scan_depth = 0;
            for (std::size_t si = 0; si < v->size(); ++si) {
                if ((*v)[si] == '(') ++scan_depth;
                else if ((*v)[si] == ')') --scan_depth;
                else if ((*v)[si] == ',' && scan_depth == 0) { cut = si; break; }
            }
            const std::string first_shadow = v->substr(0, cut);
            std::vector<std::string> toks;
            std::string cur;
            int depth = 0;
            for (const char ch : first_shadow) {
                if (ch == '(') ++depth;
                if (ch == ')') --depth;
                if (ch == ' ' && depth == 0) {
                    if (!cur.empty()) { toks.push_back(cur); cur.clear(); }
                } else {
                    cur.push_back(ch);
                }
            }
            if (!cur.empty()) toks.push_back(cur);
            // Length tokens in order: x, y, blur?, spread?; the color
            // token is whichever one ParseColor accepts. inset dropped.
            std::vector<float> lens;
            for (const auto& tok : toks) {
                if (tok == "inset") continue;
                if (const auto c = ParseColor(tok)) {
                    out.shadow_color = *c;
                } else if (const auto l = ParseLength(tok)) {
                    lens.push_back(*l);
                }
            }
            if (out.shadow_color && lens.size() >= 2) {
                out.shadow_x = lens[0];
                out.shadow_y = lens[1];
                // blur + spread combine: spread grows the shape like an
                // inflated blur for this first-pass consumption.
                out.shadow_blur = (lens.size() >= 3 ? lens[2] : 0.0f) +
                                  (lens.size() >= 4 ? lens[3] : 0.0f);
            } else {
                out.shadow_color.reset();
            }
        }
    }
    if (const std::string* v = style.Get("font-style")) {
        out.italic = (*v == "italic" || *v == "oblique");
    }
    if (const std::string* v = style.Get("text-decoration-line")) {
        int bits = 0;
        if (v->find("underline") != std::string::npos) bits |= 1;
        if (v->find("line-through") != std::string::npos) bits |= 2;
        out.text_decoration = bits;
    }
    if (const std::string* v = style.Get("accent-color")) {
        if (*v != "auto") {
            if (const auto c = ParseColor(*v)) out.accent = *c;
        }
    }
    if (const std::string* v = style.Get("font-family")) {
        // First face in the comma list, quotes stripped. Generic CSS
        // families map onto guaranteed-installed Windows faces; the
        // empty default (sans-serif/system-ui) keeps the renderer
        // default so absence of the property is indistinguishable.
        std::string first = v->substr(0, v->find(','));
        std::size_t b = first.find_first_not_of(" 	");
        std::size_t e = first.find_last_not_of(" 	");
        first = b == std::string::npos ? "" : first.substr(b, e - b + 1);
        if (first.size() >= 2 && (first.front() == '"' || first.front() == 0x27) &&
            first.back() == first.front())
            first = first.substr(1, first.size() - 2);
        if (first == "monospace") out.font_family = "Consolas";
        else if (first == "serif") out.font_family = "Georgia";
        else if (!first.empty() && first != "sans-serif" &&
                 first != "system-ui")
            out.font_family = first;
    }
    if (const std::string* v = style.Get("font-weight")) {
        // Numeric weights pass through clamped to the DirectWrite range;
        // keywords map onto the CSS standard values.
        if (*v == "normal") out.font_weight = 400;
        else if (*v == "bold") out.font_weight = 700;
        else if (*v == "lighter") out.font_weight = 300;
        else if (*v == "bolder") out.font_weight = 600;
        else {
            try {
                out.font_weight = std::clamp(std::stoi(*v), 1, 999);
            } catch (...) {}
        }
    }
    return out;
}

}  // namespace XER::UI::CSS

