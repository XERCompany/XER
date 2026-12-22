#include <cmath>
#include <sstream>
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

    // color-mix(in srgb, <color> [<pct>], <color> [<pct>]) — CSS Color 5.
    // Channel interpolation in srgb; missing percentages split the
    // remainder, both missing is 50/50.
    if (value.starts_with("color-mix(")) {
        const auto open = value.find('(');
        const auto close = value.rfind(')');
        if (open == std::string_view::npos || close <= open)
            return std::nullopt;
        const std::string inner{value.substr(open + 1, close - open - 1)};
        // Top-level comma split (nested parens in rgb()/hsl() entries).
        std::vector<std::string> parts;
        {
            std::string cur;
            int depth = 0;
            for (const char ch : inner) {
                if (ch == '(') ++depth;
                if (ch == ')') --depth;
                if (ch == ',' && depth == 0) {
                    parts.push_back(cur);
                    cur.clear();
                } else {
                    cur.push_back(ch);
                }
            }
            if (!cur.empty()) parts.push_back(cur);
        }
        if (parts.size() != 3) return std::nullopt;
        // parts[0] is the interpolation method - only srgb supported.
        {
            std::string method;
            for (const char ch : parts[0])
                if (!std::isspace(static_cast<unsigned char>(ch))) method += ch;
            if (method != "insrgb") return std::nullopt;
        }
        auto parse_entry = [](const std::string& src,
                              Theme::Color* color, float* weight)
            -> bool {
            // Split trailing percent weight from the color token: the
            // weight is the last whitespace-separated token if it ends
            // in '%' - colors themselves never do.
            std::string trimmed = src;
            auto notspace = [](int c) { return !std::isspace(c); };
            trimmed.erase(trimmed.begin(), std::find_if(trimmed.begin(), trimmed.end(), notspace));
            while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.back()))) trimmed.pop_back();
            *weight = -1.0f;
            std::string color_src = trimmed;
            const auto sp = trimmed.rfind(' ');
            if (sp != std::string::npos) {
                const std::string tail = trimmed.substr(sp + 1);
                if (!tail.empty() && tail.back() == '%') {
                    try {
                        *weight = std::stof(tail.substr(0, tail.size() - 1)) / 100.0f;
                        color_src = trimmed.substr(0, sp);
                    } catch (...) {}
                }
            }
            const auto parsed = ParseColor(color_src);
            if (!parsed) return false;
            *color = *parsed;
            return true;
        };
        Theme::Color c1{}, c2{};
        float w1 = -1.0f, w2 = -1.0f;
        if (!parse_entry(parts[1], &c1, &w1) ||
            !parse_entry(parts[2], &c2, &w2))
            return std::nullopt;
        if (w1 < 0.0f && w2 < 0.0f) { w1 = 0.5f; w2 = 0.5f; }
        else if (w1 < 0.0f) w1 = 1.0f - w2;
        else if (w2 < 0.0f) w2 = 1.0f - w1;
        const float sum = w1 + w2;
        if (sum <= 0.0f) return std::nullopt;
        auto mixc = [&](float a, float b) {
            return (a * w1 + b * w2) / sum;
        };
        Theme::Color out{mixc(c1.r, c2.r), mixc(c1.g, c2.g),
                         mixc(c1.b, c2.b), mixc(c1.a, c2.a)};
        // Spec: when the weights sum below 100%, the result alpha
        // scales by the sum - translucent mixing.
        if (sum < 1.0f) out.a *= sum;
        return out;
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
        // CSS Color 4 modern syntax: space-separated channels with the
        // alpha after a '/' - treat the slash as a separator too.
        std::replace(inner.begin(), inner.end(), '/', ' ');
        float parts[4] = {0, 0, 0, 1.0f};
        bool percent[4] = {false, false, false, false};
        int count = 0;
        const char* p = inner.c_str();
        char* end = nullptr;
        while (count < 4) {
            const float v = std::strtof(p, &end);
            if (end == p) break;
            parts[count] = v;
            // A trailing '%' on the token scales: channels are
            // 0-100%, alpha is 0-100% (vs the 0-1 float form).
            if (*end == '%') {
                percent[count] = true;
                ++end;
            }
            ++count;
            p = end;
        }
        if (count < 3) return std::nullopt;
        Theme::Color c;
        for (int k = 0; k < 3; ++k) {
            // Percent channels are already 0-1 scaled; numeric ones
            // are the classic 0-255 range.
            const float scaled = percent[k]
                ? parts[k] / 100.0f
                : parts[k] / 255.0f;
            if (k == 0) c.r = scaled;
            if (k == 1) c.g = scaled;
            if (k == 2) c.b = scaled;
        }
        c.a = (count >= 4)
            ? (percent[3] ? parts[3] / 100.0f : parts[3])
            : 1.0f;
        return c;
    }

    // hsl(h, s%, l%[, a]) / hsla(...) — CSS Color 4 conversion with
    // hue wrap-around; commas and whitespace both accepted as in rgb().
    if (value.starts_with("hsl")) {
        const auto open = value.find('(');
        const auto close = value.rfind(')');
        if (open == std::string_view::npos ||
            close == std::string_view::npos || close <= open)
            return std::nullopt;
        std::string inner{value.substr(open + 1, close - open - 1)};
        std::replace(inner.begin(), inner.end(), ',', ' ');
        std::replace(inner.begin(), inner.end(), '/', ' ');
        float parts[4] = {0, 0, 0, 1.0f};
        bool pct[3] = {false, false, false};
        int count = 0;
        const char* p = inner.c_str();
        char* end = nullptr;
        while (count < 4) {
            while (*p == ' ') ++p;
            if (*p == '\0') break;
            const float v = std::strtof(p, &end);
            if (end == p) break;
            parts[count] = v;
            if (count < 3 && *end == '%') {
                pct[count] = true;
                ++end;
            }
            ++count;
            p = end;
        }
        if (count < 3) return std::nullopt;
        float h = parts[0];
        h -= std::floor(h / 360.0f) * 360.0f;   // hue wraps
        const float s = pct[1] ? parts[1] / 100.0f : parts[1];
        const float l = pct[2] ? parts[2] / 100.0f : parts[2];
        const float a = parts[3] > 1.0f ? parts[3] / 100.0f : parts[3];
        const float c = (1.0f - std::fabs(2.0f * l - 1.0f)) * s;
        const float hp = h / 60.0f;
        const float x = c * (1.0f - std::fabs(std::fmod(hp, 2.0f) - 1.0f));
        float r = 0, g = 0, b = 0;
        if (hp < 1)      { r = c; g = x; }
        else if (hp < 2) { r = x; g = c; }
        else if (hp < 3) { g = c; b = x; }
        else if (hp < 4) { g = x; b = c; }
        else if (hp < 5) { r = x; b = c; }
        else             { r = c; b = x; }
        const float m = l - c / 2.0f;
        return Theme::Color{r + m, g + m, b + m, a};
    }

    // hwb(h w% b%[/ a]) - CSS Color 4 hue-whiteness-blackness: the pure
    // hue is mixed toward white/black; w+b over 100% normalizes to gray.
    if (value.starts_with("hwb")) {
        const auto open = value.find('(');
        const auto close = value.rfind(')');
        if (open == std::string_view::npos || close <= open)
            return std::nullopt;
        std::string inner{value.substr(open + 1, close - open - 1)};
        std::replace(inner.begin(), inner.end(), ',', ' ');
        std::replace(inner.begin(), inner.end(), '/', ' ');
        float parts[4] = {0, 0, 0, 1.0f};
        int count = 0;
        const char* p = inner.c_str();
        char* end = nullptr;
        while (count < 4) {
            while (*p == ' ') ++p;
            if (*p == '\0') break;
            const float v = std::strtof(p, &end);
            if (end == p) break;
            parts[count] = v;
            if (*end == '%') {
                parts[count] = v / 100.0f;
                ++end;
            } else if (count == 0) {
                // Hue stays bare degrees; w/b are percents per spec.
                parts[count] = v;
            } else if (v > 1.0f) {
                parts[count] = v / 100.0f;
            }
            ++count;
            p = end;
        }
        if (count < 3) return std::nullopt;
        float h = parts[0];
        h -= std::floor(h / 360.0f) * 360.0f;
        const float w = parts[1];
        const float b = parts[2];
        const float a = parts[3];
        if (w + b >= 1.0f) {
            const float gray = w / (w + b);
            return Theme::Color{gray, gray, gray, a};
        }
        // Pure hue via the HSL sector math at s=1, l=0.5.
        const float hp = h / 60.0f;
        const float x = 1.0f - std::fabs(std::fmod(hp, 2.0f) - 1.0f);
        float hr = 0, hg = 0, hb = 0;
        const int sector = static_cast<int>(std::floor(hp)) % 6;
        if (sector == 0) { hr = 1; hg = x; }
        else if (sector == 1) { hr = x; hg = 1; }
        else if (sector == 2) { hg = 1; hb = x; }
        else if (sector == 3) { hg = x; hb = 1; }
        else if (sector == 4) { hr = x; hb = 1; }
        else { hr = 1; hb = x; }
        const float scale = 1.0f - w - b;
        return Theme::Color{hr * scale + w, hg * scale + w,
                            hb * scale + w, a};
    }

    for (const auto& nc : kNamed)
        if (value == nc.name) return nc.color;
    return std::nullopt;
}

std::optional<float> ParseLength(std::string_view value, float em_base);

namespace {

// Recursive-descent evaluator for calc() arithmetic: + and - bind
// loosest, then * and /, parentheses nest. Leaves are lengths parsed
// by the outer function; multiplication/division keep exactly one
// length operand on the dimensioned side, which is all the spec's
// type checking amounts to at this granularity.
struct CalcParser {
    std::string_view s;
    float em_base;
    std::optional<float> ParseExpr();
    std::optional<float> ParseTerm();
    std::optional<float> ParseFactor();
    void SkipWs() {
        while (!s.empty() && s.front() == ' ') s.remove_prefix(1);
    }
};

std::optional<float> CalcParseLength(std::string_view value, float em_base);

std::optional<float> CalcParser::ParseExpr() {
    auto lhs = ParseTerm();
    if (!lhs) return std::nullopt;
    while (true) {
        SkipWs();
        if (s.empty() || (s.front() != '+' && s.front() != '-')) return lhs;
        // The spec requires whitespace around + and -; since lengths
        // never carry a sign here a bare sign would have tokenized
        // into the number, so accepting it is harmless.
        const char op = s.front();
        s.remove_prefix(1);
        auto rhs = ParseTerm();
        if (!rhs) return std::nullopt;
        lhs = op == '+' ? *lhs + *rhs : *lhs - *rhs;
    }
}

std::optional<float> CalcParser::ParseTerm() {
    auto lhs = ParseFactor();
    if (!lhs) return std::nullopt;
    while (true) {
        SkipWs();
        if (s.empty() || (s.front() != '*' && s.front() != '/')) return lhs;
        const char op = s.front();
        s.remove_prefix(1);
        auto rhs = ParseFactor();
        if (!rhs) return std::nullopt;
        if (op == '*') lhs = *lhs * *rhs;
        else {
            if (*rhs == 0.0f) return std::nullopt;  // division by zero
            lhs = *lhs / *rhs;
        }
    }
}

std::optional<float> CalcParser::ParseFactor() {
    SkipWs();
    if (s.empty()) return std::nullopt;
    if (s.front() == '(') {
        s.remove_prefix(1);
        auto inner = ParseExpr();
        if (!inner) return std::nullopt;
        SkipWs();
        if (s.empty() || s.front() != ')') return std::nullopt;
        s.remove_prefix(1);
        return inner;
    }
    if (s.front() == '-') {
        s.remove_prefix(1);
        auto v = ParseFactor();
        if (!v) return std::nullopt;
        return -*v;
    }
    // Leaf: consume until an operator/paren boundary and parse as a
    // plain length (which itself may be a nested calc - recurse).
    std::size_t end = 0;
    int depth = 0;
    while (end < s.size()) {
        const char c = s[end];
        if (c == '(') ++depth;
        else if (c == ')') {
            if (depth == 0) break;
            --depth;
        } else if ((c == '+' || c == '*' || c == '/') && depth == 0) {
            break;
        } else if (c == '-' && depth == 0 && end > 0 &&
                   s[end - 1] != 'e' && s[end - 1] != 'E') {
            break;
        }
        ++end;
    }
    if (end == 0) return std::nullopt;
    const auto leaf = s.substr(0, end);
    s.remove_prefix(end);
    // Plain lengths and nested calc() both resolve through the public
    // parser - only the operator grammar lives here.
    return ParseLength(leaf, em_base);
}

std::optional<float> CalcParseLength(std::string_view value, float em_base) {
    value = Trim(value);
    if (!value.starts_with("calc(") || value.back() != ')')
        return std::nullopt;
    CalcParser parser{value.substr(5, value.size() - 6), em_base};
    auto result = parser.ParseExpr();
    if (!result || !std::isfinite(*result)) return std::nullopt;
    parser.SkipWs();
    if (!parser.s.empty()) return std::nullopt;   // trailing garbage
    return result;
}

}  // namespace

std::optional<float> ParseLength(std::string_view value,
                                 float em_base) {
    value = Trim(value);
    if (value.empty()) return std::nullopt;
    if (value.starts_with("calc(")) return CalcParseLength(value, em_base);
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
    if (!std::isfinite(out * scale)) return std::nullopt;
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

static CssVisualOverrides ResolveVisuals(const Content::CSS::ComputedStyle& style, float base_size);

void ApplyCssTextOverrides(const Content::CSS::ComputedStyle& style,
                           Rendering::TextStyle* text_style) {
    if (text_style == nullptr) return;
    const auto css = ResolveVisuals(style, text_style->size);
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
    if (style.Get("text-overflow")) text_style->ellipsis = css.ellipsis;
    if (css.line_height) text_style->line_height = *css.line_height;
    if (style.Get("direction")) text_style->rtl = css.rtl;
    if (style.Get("text-indent")) text_style->text_indent = css.text_indent;
    if (style.Get("white-space")) text_style->nowrap = css.nowrap;
    if (style.Get("text-shadow")) {
        text_style->shadows.clear();
        for (const auto& s : css.text_shadows) {
            text_style->shadows.push_back({s.color, s.x, s.y, s.blur});
        }
    }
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
    return ResolveVisuals(style, 16.0f);
}

static CssVisualOverrides ResolveVisuals(const Content::CSS::ComputedStyle& style, float base_size) {
    CssVisualOverrides out;
    // currentColor resolves against the computed 'color' of the same
    // element, so it is evaluated first and captured by the resolver.
    if (const std::string* v = style.Get("color")) {
        if (const auto c = ParseColor(*v)) out.text = *c;
    }
    auto resolve_color = [&](const std::string& raw)
        -> std::optional<XER::UI::Theme::Color> {
        std::string lower = raw;
        for (auto& ch : lower) ch = static_cast<char>(std::tolower(ch));
        if (lower == "currentcolor") {
            // Fallback when no color cascaded: the spec initial is
            // canvastext - opaque black on light themes.
            return out.text.value_or(XER::UI::Theme::Color{0, 0, 0, 1});
        }
        return ParseColor(raw);
    };
    if (const std::string* v = style.Get("background-color")) {
        if (const auto c = resolve_color(*v)) out.fill = *c;
    }
    // linear-gradient() in background/background-image: the function
    // token replaces the solid fill. Grammar: optional angle (deg or
    // to-side keyword), then color stops with optional % positions.
    const char* bg_keys[] = {"background", "background-image"};
    for (const char* key : bg_keys) {
        const std::string* v = style.Get(key);
        if (v == nullptr) continue;
        // url(...) backgrounds: quoted or bare path, stored for the
        // paint path (renderer caches decoded bitmaps by path).
        const auto url_at = v->find("url(");
        if (url_at != std::string::npos) {
            const auto uclose = v->find(')', url_at);
            if (uclose != std::string::npos) {
                std::string path = v->substr(url_at + 4,
                                             uclose - url_at - 4);
                // strip quotes and whitespace
                while (!path.empty() &&
                       (path.front() == ' ' || path.front() == '"' ||
                        path.front() == '\''))
                    path.erase(path.begin());
                while (!path.empty() &&
                       (path.back() == ' ' || path.back() == '"' ||
                        path.back() == '\''))
                    path.pop_back();
                if (!path.empty()) out.background_image = path;
    if (const std::string* bs = style.Get("background-size")) {
        if (bs->find("cover") != std::string::npos) out.background_fit = 1;
        else if (bs->find("contain") != std::string::npos) out.background_fit = 2;
    }
            }
        }
        bool radial = false;
        auto fn = v->find("linear-gradient(");
        if (fn == std::string::npos) {
            fn = v->find("radial-gradient(");
            radial = fn != std::string::npos;
        }
        if (fn == std::string::npos) continue;
        const auto close = v->rfind(')');
        if (close <= fn) continue;
        std::string inner = v->substr(fn + 16, close - fn - 16);
        // split top-level commas (color functions nest parens)
        std::vector<std::string> parts;
        std::string cur;
        int depth = 0;
        for (const char ch : inner) {
            if (ch == '(') ++depth;
            if (ch == ')') --depth;
            if (ch == ',' && depth == 0) {
                parts.push_back(cur);
                cur.clear();
            } else {
                cur.push_back(ch);
            }
        }
        if (!cur.empty()) parts.push_back(cur);
        if (parts.size() < 2) continue;
        // first part may be the angle
        std::size_t first_stop = 0;
        {
            const std::string p0 = [&] {
                std::string s = parts[0];
                // trim
                const auto b = s.find_first_not_of(' ');
                const auto e = s.find_last_not_of(' ');
                return b == std::string::npos ? s : s.substr(b, e - b + 1);
            }();
            if (!radial && p0.rfind("to ", 0) == 0) {
                if (p0.find("bottom") != std::string::npos)
                    out.gradient_angle = 180.0f;
                else if (p0.find("top") != std::string::npos)
                    out.gradient_angle = 0.0f;
                else if (p0.find("right") != std::string::npos)
                    out.gradient_angle = 90.0f;
                else if (p0.find("left") != std::string::npos)
                    out.gradient_angle = 270.0f;
                first_stop = 1;
            } else if (!radial && !p0.empty() &&
                       p0.find("deg") != std::string::npos) {
                try {
                    out.gradient_angle = std::stof(p0);
                    first_stop = 1;
                } catch (...) {
                }
            }
        }
        std::vector<std::pair<float, XER::UI::Theme::Color>> stops;
        const int n_stops = static_cast<int>(parts.size()) -
                            static_cast<int>(first_stop);
        for (std::size_t k = first_stop; k < parts.size(); ++k) {
            // each stop: color token optionally followed by position %
            std::string s = parts[k];
            const auto b = s.find_first_not_of(' ');
            const auto e = s.find_last_not_of(' ');
            if (b == std::string::npos) continue;
            s = s.substr(b, e - b + 1);
            float pos = -1.0f;
            // trailing percent or fraction position
            const auto sp = s.rfind(' ');
            std::string color_tok = s;
            if (sp != std::string::npos) {
                const std::string tail = s.substr(sp + 1);
                if (!tail.empty() && tail.back() == '%') {
                    try {
                        pos = std::stof(tail.substr(0, tail.size() - 1)) /
                              100.0f;
                        color_tok = s.substr(0, sp);
                    } catch (...) {
                    }
                }
            }
            if (const auto c = resolve_color(color_tok)) {
                if (pos < 0.0f) {
                    // even distribution for unspecified positions
                    pos = n_stops > 1
                        ? static_cast<float>(k - first_stop) /
                              static_cast<float>(n_stops - 1)
                        : 0.0f;
                }
                stops.push_back({pos, *c});
            }
        }
        if (stops.size() >= 2) {
            std::sort(stops.begin(), stops.end(),
                      [](const auto& a, const auto& b) {
                          return a.first < b.first;
                      });
            out.gradient_stops = stops;
            // negative angle encodes radial — see consumption.
            if (radial) out.gradient_angle = -1.0f;
        }
    }
    if (const std::string* v = style.Get("border-width")) {
        if (const auto l = ParseLength(*v); l && *l >= 0) out.stroke_width = *l;
    }
    if (const std::string* v = style.Get("border-style")) {
        if (*v == "dashed") out.stroke_dash = 1;
        else if (*v == "dotted") out.stroke_dash = 2;
        else if (*v == "none" || *v == "hidden") {
            // Spec: none/hidden means no border regardless of width or
            // color - model it as a zero-width solid stroke.
            out.stroke_dash = 0;
            out.stroke_width = 0.0f;
        } else out.stroke_dash = 0;
    }
    if (const std::string* v = style.Get("border-color")) {
        if (const auto c = resolve_color(*v)) out.stroke = *c;
    }
    if (const std::string* v = style.Get("border-radius")) {
        if (const auto l = ParseLength(*v); l && *l >= 0) out.radius = *l;
    }
    if (const std::string* v = style.Get("font-size")) {
        if (const auto l = ParseLength(*v, base_size); l && *l > 0) out.font_size = *l;
    }
    const float font_size = out.font_size.value_or(base_size);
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
        else if (const auto l = ParseLength(*v, font_size)) out.letter_spacing = *l;
    }
    if (const std::string* v = style.Get("text-indent")) {
        if (const auto l = ParseLength(*v, font_size)) out.text_indent = *l;
    }
    if (const std::string* v = style.Get("white-space")) {
        out.nowrap = (*v == "nowrap" || *v == "pre");
    }
    if (const std::string* v = style.Get("line-height")) {
        auto value = Trim(*v);
        if (value == "normal") {
            out.line_height = 0.0f;
        } else if (!value.empty()) {
            // Parse the multiplier first. The generic length parser treats
            // a bare number as pixels, which collapses e.g. 1.5 to 1.5px.
            const bool percent = value.ends_with('%');
            if (percent) value.remove_suffix(1);
            float multiplier = 0;
            const auto end = value.data() + value.size();
            const auto [ptr, ec] = std::from_chars(value.data(), end, multiplier);
            if (ec == std::errc{} && ptr == end) {
                const float height = font_size * (percent ? multiplier / 100 : multiplier);
                if (height > 0 && std::isfinite(height)) out.line_height = height;
            } else if (!percent) {
                if (const auto l = ParseLength(value, font_size); l && *l > 0)
                    out.line_height = *l;
            }
        }
    }
    if (const std::string* v = style.Get("text-overflow")) {
        out.ellipsis = (*v == "ellipsis");
    }
    if (const std::string* v = style.Get("caret-color")) {
        if (*v != "auto") {
            if (const auto c = resolve_color(*v)) out.caret_color = *c;
        }
    }
    if (const std::string* v = style.Get("direction")) {
        out.rtl = (*v == "rtl");
    }
    if (const std::string* v = style.Get("pointer-events")) {
        out.pointer_events_none = (*v == "none");
    }
    if (const std::string* v = style.Get("transition-duration")) {
        // Seconds or milliseconds; first comma entry only (the v1
        // single-property model has no use for per-property lists).
        std::string first = v->substr(0, v->find(','));
        float mult = 1.0f;
        if (first.size() > 2 && first.substr(first.size() - 2) == "ms") {
            mult = 0.001f;
            first = first.substr(0, first.size() - 2);
        } else if (!first.empty() && first.back() == 's') {
            first.pop_back();
        }
        try {
            out.transition_duration = std::stof(first) * mult;
        } catch (...) {}
    }
    if (const std::string* v = style.Get("transition-delay")) {
        std::string first = v->substr(0, v->find(','));
        float mult = 1.0f;
        if (first.size() > 2 && first.substr(first.size() - 2) == "ms") {
            mult = 0.001f;
            first = first.substr(0, first.size() - 2);
        } else if (!first.empty() && first.back() == 's') {
            first.pop_back();
        }
        try {
            out.transition_delay = std::stof(first) * mult;
        } catch (...) {}
    }
    if (const std::string* v = style.Get("transition-property")) {
        out.transition_opacity =
            v->find("opacity") != std::string::npos ||
            v->find("all") != std::string::npos;
        out.transition_fill =
            v->find("background") != std::string::npos ||
            v->find("all") != std::string::npos;
        out.transition_transform =
            v->find("transform") != std::string::npos ||
            v->find("all") != std::string::npos;
        out.transition_border =
            v->find("border") != std::string::npos ||
            v->find("all") != std::string::npos;
    } else if (out.transition_duration) {
        // Spec default is "all": a duration without an explicit
        // property list still animates the supported channels.
        out.transition_opacity = true;
        out.transition_fill = true;
        out.transition_transform = true;
        out.transition_border = true;
    }
    if (const std::string* v = style.Get("transition-timing-function")) {
        // Named presets carry their spec control-point curves; the
        // linear/ease int stays for the fast path in interpolation.
        if (*v == "linear") {
            out.transition_ease = 0;
        } else if (*v == "ease-in") {
            out.bezier[0] = 0.42f; out.bezier[1] = 0.0f;
            out.bezier[2] = 1.0f;  out.bezier[3] = 1.0f;
        } else if (*v == "ease-out") {
            out.bezier[0] = 0.0f;  out.bezier[1] = 0.0f;
            out.bezier[2] = 0.58f; out.bezier[3] = 1.0f;
        } else if (*v == "ease-in-out") {
            out.bezier[0] = 0.42f; out.bezier[1] = 0.0f;
            out.bezier[2] = 0.58f; out.bezier[3] = 1.0f;
        } else if (v->rfind("steps(", 0) == 0) {
            const auto open = v->find('(');
            const auto close = v->rfind(')');
            if (close > open) {
                std::string inner = v->substr(open + 1, close - open - 1);
                std::replace(inner.begin(), inner.end(), ',', ' ');
                std::istringstream in(inner);
                int n = 0;
                std::string jump;
                in >> n >> jump;
                if (n >= 1) {
                    out.steps_count = n;
                    if (jump == "jump-start") out.steps_jump = 1;
                    else if (jump == "jump-none") out.steps_jump = 2;
                    else if (jump == "jump-both") out.steps_jump = 3;
                    else out.steps_jump = 0;  // jump-end/default
                    out.transition_ease = 3;
                }
            }
        } else if (v->rfind("cubic-bezier(", 0) == 0) {
            const auto open = v->find('(');
            const auto close = v->rfind(')');
            if (close > open) {
                std::string inner = v->substr(open + 1, close - open - 1);
                std::replace(inner.begin(), inner.end(), ',', ' ');
                float pts[4];
                int n = 0;
                const char* bp = inner.c_str();
                char* bend = nullptr;
                while (n < 4) {
                    const float f = std::strtof(bp, &bend);
                    if (bend == bp) break;
                    pts[n++] = f;
                    bp = bend;
                }
                if (n == 4) {
                    for (int k = 0; k < 4; ++k) out.bezier[k] = pts[k];
                    // Custom curves bypass the fast-path presets.
                    out.transition_ease = 2;
                }
            }
        } else if (v->rfind("spring", 0) == 0) {
            // XER signature timing: spring([stiffness] [damping]) —
            // physics-based damped oscillator browsers do not have.
            out.transition_ease = 4;
            const auto open = v->find('(');
            const auto close = v->rfind(')');
            if (open != std::string::npos && close > open) {
                std::string inner = v->substr(open + 1, close - open - 1);
                std::replace(inner.begin(), inner.end(), ',', ' ');
                const char* bp = inner.c_str();
                char* bend = nullptr;
                const float k = std::strtof(bp, &bend);
                if (bend != bp) {
                    out.spring_stiffness = k;
                    bp = bend;
                    const float c = std::strtof(bp, &bend);
                    if (bend != bp) out.spring_damping = c;
                }
            }
        } else {
            out.transition_ease = 1;  // ease + unknown keywords
        }
    }
    // animation shorthand: name, then time values in order
    // (duration first, delay second), iteration count or infinite.
    if (const std::string* v = style.Get("animation")) {
        std::size_t pos = 0;
        bool duration_taken = false;
        while (pos < v->size()) {
            while (pos < v->size() && (*v)[pos] == ' ') ++pos;
            std::size_t end = pos;
            while (end < v->size() && (*v)[end] != ' ') ++end;
            const std::string tok = v->substr(pos, end - pos);
            pos = end;
            if (tok.empty()) continue;
            if (tok == "infinite") {
                out.animation_iterations = -1.0f;
            } else if (!tok.empty() && tok.back() == 's') {
                // time token (s or ms)
                try {
                    float secs = std::stof(tok);
                    if (tok.size() >= 2 && tok[tok.size() - 2] == 'm')
                        secs /= 1000.0f;
                    if (!duration_taken) {
                        out.animation_duration = secs;
                        duration_taken = true;
                    } else {
                        out.animation_delay = secs;
                    }
                } catch (...) {
                }
            } else if (tok == "linear" || tok == "ease" ||
                       tok == "ease-in" || tok == "ease-out" ||
                       tok == "ease-in-out" ||
                       tok.rfind("cubic-bezier(", 0) == 0 ||
                       tok.rfind("steps(", 0) == 0) {
                // timing keywords accepted, v1 keyframe interpolation
                // is linear between stops - documented limitation.
            } else if (tok == "none") {
                out.animation_name.clear();
                out.animation_duration = 0.0f;
            } else {
                // bare number = iteration count; otherwise the name.
                bool numeric = !tok.empty() &&
                    (std::isdigit(static_cast<unsigned char>(tok[0])) ||
                     tok[0] == '.');
                if (numeric) {
                    try {
                        out.animation_iterations = std::stof(tok);
                    } catch (...) {
                    }
                } else if (out.animation_name.empty()) {
                    out.animation_name = tok;
                }
            }
        }
    }
    if (const std::string* v = style.Get("animation-name")) {
        out.animation_name = (*v == "none") ? "" : *v;
    }
    if (const std::string* v = style.Get("animation-duration")) {
        if (!v->empty() && v->back() == 's') {
            try {
                float secs = std::stof(*v);
                if (v->size() >= 2 && (*v)[v->size() - 2] == 'm')
                    secs /= 1000.0f;
                out.animation_duration = secs;
            } catch (...) {
            }
        }
    }
    if (const std::string* v = style.Get("animation-iteration-count")) {
        if (*v == "infinite") out.animation_iterations = -1.0f;
        else {
            try {
                out.animation_iterations = std::stof(*v);
            } catch (...) {
            }
        }
    }

    // transition shorthand: duration is the FIRST time value; the
    // property keyword may precede it.
    if (const std::string* v = style.Get("transition")) {
        {
            std::size_t pos = 0;
            bool shorthand_duration_taken = false;
            // Note: whitespace-separated scanning means functional
            // timing tokens (cubic-bezier/steps) only survive when
            // written without inner spaces - the common minified form.
            while (pos < v->size()) {
                while (pos < v->size() && (*v)[pos] == ' ') ++pos;
                std::size_t end = pos;
                while (end < v->size() && (*v)[end] != ' ') ++end;
                const std::string tok = v->substr(pos, end - pos);
                pos = end;
                if (tok.empty()) continue;
                if (tok == "opacity" || tok == "all")
                    out.transition_opacity = true;
                if (tok == "background-color" || tok == "background" ||
                    tok == "all")
                    out.transition_fill = true;
                if (tok == "transform" || tok == "all")
                    out.transition_transform = true;
                if (tok == "border-color" || tok == "border" || tok == "all")
                    out.transition_border = true;
                else if (tok == "linear") out.transition_ease = 0;
                else if (tok == "ease-in" || tok == "ease-out" ||
                         tok == "ease-in-out") {
                    // Mirror the longhand preset curves.
                    if (tok == "ease-in") {
                        out.bezier[0] = 0.42f; out.bezier[1] = 0.0f;
                        out.bezier[2] = 1.0f;  out.bezier[3] = 1.0f;
                    } else if (tok == "ease-out") {
                        out.bezier[0] = 0.0f;  out.bezier[1] = 0.0f;
                        out.bezier[2] = 0.58f; out.bezier[3] = 1.0f;
                    } else {
                        out.bezier[0] = 0.42f; out.bezier[1] = 0.0f;
                        out.bezier[2] = 0.58f; out.bezier[3] = 1.0f;
                    }
                    out.transition_ease = 2;
                }
                else if (tok.rfind("spring", 0) == 0) {
                    out.transition_ease = 4;
                    const auto open = tok.find('(');
                    const auto close = tok.rfind(')');
                    if (open != std::string::npos && close > open) {
                        std::string inner =
                            tok.substr(open + 1, close - open - 1);
                        std::replace(inner.begin(), inner.end(), ',', ' ');
                        const char* bp = inner.c_str();
                        char* bend = nullptr;
                        const float k = std::strtof(bp, &bend);
                        if (bend != bp) {
                            out.spring_stiffness = k;
                            bp = bend;
                            const float c = std::strtof(bp, &bend);
                            if (bend != bp) out.spring_damping = c;
                        }
                    }
                }
                else if (tok.rfind("cubic-bezier(", 0) == 0 ||
                         tok.rfind("steps(", 0) == 0) {
                    // Reuse the longhand parser by parsing the token as
                    // a timing function value.
                    std::string tv = tok;
                    if (tv.rfind("cubic-bezier(", 0) == 0) {
                        const auto open = tv.find('(');
                        const auto close = tv.rfind(')');
                        if (close > open) {
                            std::string inner = tv.substr(open + 1, close - open - 1);
                            std::replace(inner.begin(), inner.end(), ',', ' ');
                            float pts[4];
                            int n = 0;
                            const char* bp = inner.c_str();
                            char* bend = nullptr;
                            while (n < 4) {
                                const float f = std::strtof(bp, &bend);
                                if (bend == bp) break;
                                pts[n++] = f;
                                bp = bend;
                            }
                            if (n == 4) {
                                for (int k = 0; k < 4; ++k) out.bezier[k] = pts[k];
                                out.transition_ease = 2;
                            }
                        }
                    } else {
                        const auto open = tv.find('(');
                        const auto close = tv.rfind(')');
                        if (close > open) {
                            std::string inner = tv.substr(open + 1, close - open - 1);
                            std::replace(inner.begin(), inner.end(), ',', ' ');
                            std::istringstream in(inner);
                            int n = 0;
                            std::string jump;
                            in >> n >> jump;
                            if (n >= 1) {
                                out.steps_count = n;
                                if (jump == "jump-start") out.steps_jump = 1;
                                else if (jump == "jump-none") out.steps_jump = 2;
                                else if (jump == "jump-both") out.steps_jump = 3;
                                else out.steps_jump = 0;
                                out.transition_ease = 3;
                            }
                        }
                    }
                }
                else if (std::isdigit(static_cast<unsigned char>(tok[0])) ||
                         tok[0] == '.') {
                    std::string num = tok;
                    float mult = 1.0f;
                    if (num.size() > 2 && num.substr(num.size() - 2) == "ms") {
                        mult = 0.001f;
                        num = num.substr(0, num.size() - 2);
                    } else if (!num.empty() && num.back() == 's') {
                        num.pop_back();
                    }
                    try {
                        // Spec: the first time value is the duration,
                        // the second is the delay.
                        if (!shorthand_duration_taken) {
                            // First time is always the duration slot -
                            // consumed even when a longhand already won.
                            shorthand_duration_taken = true;
                            if (!out.transition_duration) {
                                out.transition_duration =
                                    std::stof(num) * mult;
                            }
                        } else {
                            out.transition_delay = std::stof(num) * mult;
                        }
                    } catch (...) {}
                }
            }
        }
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
        if (const auto c = resolve_color(*v)) out.outline_color = *c;
    }
    if (const std::string* v = style.Get("outline-style")) {
        if (*v == "dashed") out.outline_dash = 1;
        else if (*v == "dotted") out.outline_dash = 2;
        else out.outline_dash = 0;
    }
    if (const std::string* v = style.Get("outline-width")) {
        if (const auto l = ParseLength(*v)) out.outline_width = *l;
    }
    if (const std::string* v = style.Get("outline-offset")) {
        if (const auto l = ParseLength(*v)) out.outline_offset = *l;
    }
    auto parse_shadow_layers = [&](const std::string& value,
                                   std::vector<CssVisualOverrides::ShadowLayer>* dst) {
        if (value == "none") return;
        {
            // Split comma-separated shadow layers at paren depth zero
            // (rgba() commas must not cut), then parse each layer the
            // same way: lengths in order x, y, blur?, spread? with
            // spread folded into blur, color from whichever token
            // parses as one, inset dropped.
            std::vector<std::string> layers;
            std::string cur_layer;
            int split_depth = 0;
            for (const char ch : value) {
                if (ch == '(') ++split_depth;
                if (ch == ')') --split_depth;
                if (ch == ',' && split_depth == 0) {
                    layers.push_back(cur_layer);
                    cur_layer.clear();
                } else {
                    cur_layer.push_back(ch);
                }
            }
            if (!cur_layer.empty()) layers.push_back(cur_layer);
            for (const auto& layer_src : layers) {
                std::vector<std::string> toks;
                std::string cur;
                int depth = 0;
                for (const char ch : layer_src) {
                    if (ch == '(') ++depth;
                    if (ch == ')') --depth;
                    if (ch == ' ' && depth == 0) {
                        if (!cur.empty()) { toks.push_back(cur); cur.clear(); }
                    } else {
                        cur.push_back(ch);
                    }
                }
                if (!cur.empty()) toks.push_back(cur);
                std::vector<float> lens;
                CssVisualOverrides::ShadowLayer layer;
                bool have_color = false;
                for (const auto& tok : toks) {
                    if (tok == "inset") continue;
                    if (const auto c = resolve_color(tok)) {
                        layer.color = *c;
                        have_color = true;
                    } else if (const auto l = ParseLength(tok)) {
                        lens.push_back(*l);
                    }
                }
                if (!have_color) {
                    // Spec: an omitted shadow color is currentColor.
                    if (const auto c = resolve_color("currentColor")) {
                        layer.color = *c;
                        have_color = true;
                    }
                }
                if (have_color && lens.size() >= 2) {
                    layer.x = lens[0];
                    layer.y = lens[1];
                    layer.blur = lens.size() >= 3 ? lens[2] : 0.0f;
                    // The 4th length is spread: geometry expansion,
                    // not extra blur - kept separate so the renderer
                    // inflates the shadow rect properly.
                    layer.spread = lens.size() >= 4 ? lens[3] : 0.0f;
                    dst->push_back(layer);
                }
            }
        }
    };
    if (const std::string* v = style.Get("box-shadow")) {
        parse_shadow_layers(*v, &out.shadows);
    }
    if (const std::string* v = style.Get("text-shadow")) {
        // Same layer grammar as box-shadow; blur is parsed but the v1
        // text renderer draws sharp offset copies (no blur pass).
        parse_shadow_layers(*v, &out.text_shadows);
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
    if (const std::string* v = style.Get("-xer-glow")) {
        // -xer-glow: <color> <radius> [intensity]
        std::vector<std::string> toks;
        std::string cur;
        int depth = 0;
        for (const char ch : *v) {
            if (ch == '(') ++depth;
            if (ch == ')') --depth;
            if (ch == ' ' && depth == 0) {
                if (!cur.empty()) { toks.push_back(cur); cur.clear(); }
            } else {
                cur.push_back(ch);
            }
        }
        if (!cur.empty()) toks.push_back(cur);
        std::vector<float> nums;
        for (const auto& tok : toks) {
            if (const auto c = resolve_color(tok)) {
                out.glow_color = *c;
            } else if (const auto l = ParseLength(tok)) {
                nums.push_back(*l);
            } else {
                try {
                    nums.push_back(std::stof(tok));
                } catch (...) {
                }
            }
        }
        if (!nums.empty()) out.glow_radius = nums[0];
        if (nums.size() > 1) out.glow_intensity = nums[1];
    }
    if (const std::string* v = style.Get("-xer-hue-shift")) {
        // -xer-hue-shift: <degrees-per-second> — plain number or a
        // deg/s spelling; negatives rotate backwards.
        std::string num = *v;
        const auto slash = num.find('/');
        if (slash != std::string::npos) num = num.substr(0, slash);
        const auto degpos = num.find("deg");
        if (degpos != std::string::npos) num = num.substr(0, degpos);
        try {
            out.hue_shift_rate = std::stof(num);
        } catch (...) {
        }
    }
    if (const std::string* v = style.Get("-xer-shimmer")) {
        // -xer-shimmer: <seconds> | <seconds>s — sweep period.
        std::string num = *v;
        if (!num.empty() && num.back() == 's' &&
            !(num.size() >= 2 && num[num.size() - 2] == 'm')) {
            num.pop_back();
        }
        try {
            out.shimmer_period = std::stof(num);
        } catch (...) {
        }
    }
    if (const std::string* v = style.Get("-xer-shimmer-color")) {
        if (const auto c = resolve_color(*v)) out.shimmer_color = *c;
    }
    if (const std::string* v = style.Get("backdrop-filter")) {
        const auto open = v->find("blur(");
        if (open != std::string::npos) {
            if (const auto l = ParseLength(v->substr(open + 5)))
                out.backdrop_blur = *l;
        }
    }
    // XER alias: -xer-vibrancy <radius> — the same frosted material,
    // named for the platform-native acrylic/vibrancy concept.
    if (const std::string* v = style.Get("-xer-vibrancy")) {
        if (const auto l = ParseLength(*v)) out.backdrop_blur = *l;
    }
    if (const std::string* v = style.Get("accent-color")) {
        if (*v != "auto") {
            if (const auto c = resolve_color(*v)) out.accent = *c;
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

bool SampleKeyframes(const std::vector<Content::CSS::KeyframeStop>& stops,
                     float progress,
                     float* opacity,
                     Theme::Color* fill,
                     float* tx, float* ty,
                     float* scale_x, float* scale_y) {
    if (stops.empty()) return false;
    // Per spec, each property resolves against the surrounding stops
    // THAT DECLARE IT - a frame pair where one side omits the property
    // does not freeze the channel at the neighbor's value.
    auto surrounding = [&](const char* name)
            -> std::pair<const Content::CSS::KeyframeStop*,
                         const Content::CSS::KeyframeStop*> {
        const Content::CSS::KeyframeStop* lo = nullptr;
        const Content::CSS::KeyframeStop* hi = nullptr;
        for (const auto& s : stops) {
            bool declares = false;
            for (const auto& d : s.declarations)
                if (d.property == name) { declares = true; break; }
            if (!declares) continue;
            if (s.offset <= progress) lo = &s;
            if (s.offset > progress && hi == nullptr) hi = &s;
        }
        if (lo == nullptr && hi != nullptr) lo = hi;
        if (hi == nullptr && lo != nullptr) hi = lo;
        return {lo, hi};
    };
    auto value_of = [](const Content::CSS::KeyframeStop& s,
                       const char* name) -> const std::string* {
        for (const auto& d : s.declarations)
            if (d.property == name) return &d.value;
        return nullptr;
    };

    if (opacity != nullptr) {
        const auto [lo, hi] = surrounding("opacity");
        if (lo != nullptr) {
            const float span = hi->offset - lo->offset;
            const float local = span > 0.0f
                ? std::clamp((progress - lo->offset) / span, 0.0f, 1.0f)
                : 0.0f;
            try {
                const float fa = std::stof(*value_of(*lo, "opacity"));
                const float fb = std::stof(*value_of(*hi, "opacity"));
                *opacity = fa + (fb - fa) * local;
            } catch (...) {
            }
        }
    }
    if (fill != nullptr) {
        const auto [lo, hi] = surrounding("background-color");
        if (lo != nullptr) {
            const float span = hi->offset - lo->offset;
            const float local = span > 0.0f
                ? std::clamp((progress - lo->offset) / span, 0.0f, 1.0f)
                : 0.0f;
            const auto ca = ParseColor(*value_of(*lo, "background-color"));
            const auto cb = ParseColor(*value_of(*hi, "background-color"));
            if (ca && cb) {
                auto mixc = [&](float x, float y) {
                    return x + (y - x) * local;
                };
                *fill = {mixc(ca->r, cb->r), mixc(ca->g, cb->g),
                         mixc(ca->b, cb->b), mixc(ca->a, cb->a)};
            }
        }
    }
    if (tx != nullptr) {
        // transform: translate/scale fragments parse per stop and
        // interpolate component-wise — mirrors the transition channel.
        const auto [lo, hi] = surrounding("transform");
        if (lo != nullptr) {
            const float span = hi->offset - lo->offset;
            const float local = span > 0.0f
                ? std::clamp((progress - lo->offset) / span, 0.0f, 1.0f)
                : 0.0f;
            auto parse_tf = [](const std::string& v, float* out_tx,
                               float* out_ty, float* out_sx, float* out_sy) {
                auto nums = [&](const std::string& fn,
                                std::vector<float>* outv) {
                    const auto open = v.find(fn + "(");
                    if (open == std::string::npos) return;
                    const auto close = v.find(')', open);
                    const std::string body = v.substr(
                        open + fn.size() + 1, close - open - fn.size() - 1);
                    std::string cur;
                    for (const char ch : body) {
                        if (ch == ',') {
                            try { outv->push_back(std::stof(cur)); } catch (...) {}
                            cur.clear();
                        } else {
                            cur.push_back(ch);
                        }
                    }
                    if (!cur.empty()) {
                        try { outv->push_back(std::stof(cur)); } catch (...) {}
                    }
                };
                std::vector<float> tv, sv;
                nums("translate", &tv);
                nums("scale", &sv);
                if (tv.size() >= 2) { *out_tx = tv[0]; *out_ty = tv[1]; }
                if (!sv.empty()) {
                    *out_sx = sv[0];
                    *out_sy = sv.size() > 1 ? sv[1] : sv[0];
                }
            };
            float ax = 0.0f, ay = 0.0f, asx = 1.0f, asy = 1.0f;
            float bx = 0.0f, by = 0.0f, bsx = 1.0f, bsy = 1.0f;
            parse_tf(*value_of(*lo, "transform"), &ax, &ay, &asx, &asy);
            parse_tf(*value_of(*hi, "transform"), &bx, &by, &bsx, &bsy);
            auto mixf = [&](float a, float b) { return a + (b - a) * local; };
            *tx = mixf(ax, bx);
            if (ty) *ty = mixf(ay, by);
            if (scale_x) *scale_x = mixf(asx, bsx);
            if (scale_y) *scale_y = mixf(asy, bsy);
        }
    }
    return true;
}

}  // namespace XER::UI::CSS

