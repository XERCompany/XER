#include "content/css/stylesheet_parser.h"

#include <cctype>

namespace XER::Content::CSS {

namespace {

std::string Trim(const std::string& s) {
    std::size_t b = 0, e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1])))
        --e;
    return s.substr(b, e - b);
}

// Removes /* ... */ comments.
std::string StripComments(const std::string& css) {
    std::string out;
    for (std::size_t i = 0; i < css.size(); ++i) {
        if (i + 1 < css.size() && css[i] == '/' && css[i + 1] == '*') {
            const std::size_t end = css.find("*/", i + 2);
            i = end == std::string::npos ? css.size() : end + 1;
            continue;
        }
        out += css[i];
    }
    return out;
}

}  // namespace

namespace {

// Expands CSS shorthands into their longhands at parse time, so the
// cascade/consumption layers only ever see canonical properties.
//   border: <width> <style> <color>  — any order, any subset
//   background: <color> ...          — color extraction only for now
void ExpandShorthands(std::vector<StyleDeclaration>* decls) {
    std::vector<StyleDeclaration> out;
    for (auto& d : *decls) {
        if (d.property == "border") {
            // Tokenize: a length token is the width, a color token the
            // color, anything else the style keyword.
            std::string width, color, style_kw;
            std::size_t pos = 0;
            while (pos < d.value.size()) {
                while (pos < d.value.size() && d.value[pos] == ' ') ++pos;
                std::size_t end = pos;
                while (end < d.value.size() && d.value[end] != ' ') ++end;
                const std::string tok = d.value.substr(pos, end - pos);
                pos = end;
                if (tok.empty()) continue;
                const bool lengthy =
                    std::isdigit(static_cast<unsigned char>(tok[0])) ||
                    tok[0] == '.';
                if (lengthy) {
                    width = tok;
                } else if (tok[0] == '#' || tok.rfind("rgb", 0) == 0) {
                    color = tok;
                } else {
                    // Named colors land in style too rarely to matter;
                    // known border-style keywords get priority.
                    static const char* kStyles[] = {
                        "solid", "dashed", "dotted", "none", "hidden",
                        "double", "groove", "ridge", "inset", "outset"};
                    bool is_style = false;
                    for (const auto* s : kStyles)
                        if (tok == s) { is_style = true; break; }
                    if (is_style) style_kw = tok;
                    else color = tok;  // named color
                }
            }
            if (!width.empty())
                out.push_back({"border-width", width, d.important});
            if (!style_kw.empty())
                out.push_back({"border-style", style_kw, d.important});
            if (!color.empty())
                out.push_back({"border-color", color, d.important});
            continue;
        }
        if (d.property == "background") {
            // First color-ish token becomes background-color; images/
            // positions are dropped (no consumption path yet).
            std::size_t pos = 0;
            while (pos < d.value.size()) {
                while (pos < d.value.size() && d.value[pos] == ' ') ++pos;
                std::size_t end = pos;
                while (end < d.value.size() && d.value[end] != ' ') ++end;
                const std::string tok = d.value.substr(pos, end - pos);
                pos = end;
                if (tok.empty()) continue;
                if (tok[0] == '#' || tok.rfind("rgb", 0) == 0 ||
                    (std::isalpha(static_cast<unsigned char>(tok[0])) &&
                     tok.find('(') == std::string::npos)) {
                    out.push_back({"background-color", tok, d.important});
                    break;
                }
            }
            continue;
        }
        out.push_back(std::move(d));
    }
    *decls = std::move(out);
}

}  // namespace

StyleSheet ParseStyleSheet(const std::string& css_text,
                           CascadeOrigin origin) {
    StyleSheet sheet;
    sheet.origin = origin;
    const std::string css = StripComments(css_text);
    std::size_t i = 0;
    while (i < css.size()) {
        const std::size_t open = css.find('{', i);
        if (open == std::string::npos) break;
        const std::size_t close = css.find('}', open);
        if (close == std::string::npos) break;
        const std::string selector_text = Trim(css.substr(i, open - i));
        const std::string body = css.substr(open + 1, close - open - 1);
        i = close + 1;
        if (selector_text.empty()) continue;

        std::vector<StyleDeclaration> decls;
        std::size_t d = 0;
        while (d < body.size()) {
            const std::size_t semi = body.find(';', d);
            const std::string decl = body.substr(
                d, semi == std::string::npos ? semi : semi - d);
            d = semi == std::string::npos ? body.size() : semi + 1;
            const std::size_t colon = decl.find(':');
            if (colon == std::string::npos) continue;
            auto prop = Trim(decl.substr(0, colon));
            auto val = Trim(decl.substr(colon + 1));
            bool important = false;
            // !important — case-insensitive trailing marker, per spec.
            if (val.size() >= 10) {
                const std::size_t bang = val.rfind('!');
                if (bang != std::string::npos) {
                    std::string suffix = Trim(val.substr(bang + 1));
                    for (auto& c : suffix)
                        c = static_cast<char>(
                            std::tolower(static_cast<unsigned char>(c)));
                    if (suffix == "important") {
                        important = true;
                        val = Trim(val.substr(0, bang));
                    }
                }
            }
            if (!prop.empty() && !val.empty())
                decls.push_back(
                    {std::move(prop), std::move(val), important});
        }
        if (decls.empty()) continue;
        ExpandShorthands(&decls);

        for (auto& sel : ParseSelectorList(selector_text)) {
            StyleRule rule;
            rule.selector = std::move(sel);
            rule.declarations = decls;
            rule.text = selector_text;
            sheet.rules.push_back(std::move(rule));
        }
    }
    return sheet;
}


}  // namespace XER::Content::CSS
