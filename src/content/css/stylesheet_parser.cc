#ifdef _WIN32
#include <cstdio>
#include <windows.h>
#endif
#include <algorithm>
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
        if (d.property == "outline") {
            // Same shape as border: length token is the width, color
            // token the color, style keywords dropped.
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
                if (lengthy) width = tok;
                else if (tok == "dashed" || tok == "dotted" ||
                         tok == "solid" || tok == "double")
                    style_kw = tok;
                else if (tok[0] == '#' || tok.rfind("rgb", 0) == 0) color = tok;
                else if (tok != "auto" && tok != "none" &&
                         color.empty())
                    color = tok;   // named color
            }
            if (!width.empty())
                out.push_back({"outline-width", width, d.important});
            if (!color.empty())
                out.push_back({"outline-color", color, d.important});
            if (!style_kw.empty())
                out.push_back({"outline-style", style_kw, d.important});
            continue;
        }
        if (d.property == "text-decoration") {
            // Shorthand's line component becomes text-decoration-line;
            // color/style/thickness tokens are dropped (no consumption
            // path yet). Parse-time expansion gives correct cascade
            // ordering against the longhand for free.
            std::string line;
            std::size_t pos = 0;
            while (pos < d.value.size()) {
                while (pos < d.value.size() && d.value[pos] == ' ') ++pos;
                std::size_t end = pos;
                while (end < d.value.size() && d.value[end] != ' ') ++end;
                const std::string tok = d.value.substr(pos, end - pos);
                pos = end;
                if (tok == "underline" || tok == "line-through" ||
                    tok == "overline" || tok == "none") {
                    if (!line.empty() && !tok.empty()) line.push_back(' ');
                    line += tok;
                }
            }
            if (!line.empty())
                out.push_back({"text-decoration-line", line, d.important});
            continue;
        }
        if (d.property == "background") {
            // Gradient functions carry their own commas/parens, so they
            // cannot be tokenized as colors — pass the value through as
            // background-image where the visual parser picks it up.
            if (d.value.find("linear-gradient(") != std::string::npos ||
                d.value.find("radial-gradient(") != std::string::npos) {
                out.push_back({"background-image", d.value, d.important});
                continue;
            }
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

namespace {

// Finds the brace matching |open| (which indexes a '{'), depth-counted
// so nested blocks (@media and future at-rules) are skipped intact.
std::size_t MatchBrace(const std::string& css, std::size_t open) {
    int depth = 0;
    for (std::size_t k = open; k < css.size(); ++k) {
        if (css[k] == '{') ++depth;
        else if (css[k] == '}' && --depth == 0) return k;
    }
    return std::string::npos;
}

// XER system(NAME): OS-provided values resolved at sheet parse time.
// theme -> "dark"/"light" keyword; accent -> #rrggbb of the OS accent
// color. Unknown names resolve to the empty string.
inline std::string ResolveSystemValue(const std::string& name) {
#ifdef _WIN32
    if (name == "accent") {
        // DWM colorization color: ABGR in the registry.
        HKEY key = nullptr;
        if (RegOpenKeyExA(HKEY_CURRENT_USER,
                          "Software\\Microsoft\\Windows\\DWM", 0,
                          KEY_READ, &key) == ERROR_SUCCESS) {
            DWORD value = 0;
            DWORD size = sizeof(value);
            DWORD type = 0;
            if (RegQueryValueExA(key, "ColorizationColor", nullptr, &type,
                                 reinterpret_cast<LPBYTE>(&value),
                                 &size) == ERROR_SUCCESS &&
                type == REG_DWORD) {
                RegCloseKey(key);
                char hex[8];
                std::snprintf(hex, sizeof(hex), "%02x%02x%02x",
                              value & 0xFF, (value >> 8) & 0xFF,
                              (value >> 16) & 0xFF);
                return std::string("#") + hex;
            }
            RegCloseKey(key);
        }
        return "#0078d4";  // the default Windows accent
    }
    if (name == "theme") {
        HKEY key = nullptr;
        if (RegOpenKeyExA(HKEY_CURRENT_USER,
                          "Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                          0, KEY_READ, &key) == ERROR_SUCCESS) {
            DWORD value = 1;
            DWORD size = sizeof(value);
            DWORD type = 0;
            if (RegQueryValueExA(key, "AppsUseLightTheme", nullptr, &type,
                                 reinterpret_cast<LPBYTE>(&value),
                                 &size) == ERROR_SUCCESS &&
                type == REG_DWORD) {
                RegCloseKey(key);
                return value == 0 ? "dark" : "light";
            }
            RegCloseKey(key);
        }
        return "light";
    }
#endif
    if (name == "theme") return "light";
    return {};
}

// Substitutes XER value functions in a declaration value:
//   get(NAME)     — the sheet environment value of NAME
//   system(NAME)  — the OS-provided value
// Substitution is textual and single-pass; unknown names leave the
// token intact so a misspelled get() degrades to an invalid value
// rather than vanishing silently.
inline std::string SubstituteXerFunctions(const std::string& value,
                                          const StyleSheet& sheet) {
    std::string out;
    std::size_t i = 0;
    while (i < value.size()) {
        const bool is_get = value.compare(i, 4, "get(") == 0;
        const bool is_sys = value.compare(i, 7, "system(") == 0;
        if (!is_get && !is_sys) {
            out.push_back(value[i++]);
            continue;
        }
        const std::size_t open = i + (is_get ? 3 : 6);
        const std::size_t close = value.find(')', open);
        if (close == std::string::npos) {
            out += value.substr(i);
            break;
        }
        const std::string name = Trim(value.substr(open + 1, close - open - 1));
        std::string replacement;
        if (is_get) {
            const auto it = sheet.environment.find(name);
            if (it != sheet.environment.end()) replacement = it->second;
        } else {
            replacement = ResolveSystemValue(name);
        }
        if (replacement.empty()) {
            out += value.substr(i, close - i + 1);  // keep the token
        } else {
            out += replacement;
        }
        i = close + 1;
    }
    return out;
}

void ParseRulesInto(const std::string& css, const std::string& media,
                    StyleSheet* sheet);

// @media <query> { ... } — the inner block re-enters the regular rule
// parser with the query stamped on every produced rule; nested @media
// composes with " and ".
void ParseMediaBlock(const std::string& query, const std::string& body,
                     const std::string& parent_media, StyleSheet* sheet) {
    std::string q = Trim(query);
    std::string composed = parent_media.empty()
        ? q
        : (q.empty() ? parent_media : parent_media + " and " + q);
    ParseRulesInto(body, composed, sheet);
}

void ParseRulesInto(const std::string& css_in, const std::string& media,
                    StyleSheet* sheet) {
    // XER @environment statements are brace-less at-rules:
    //   @environment set(NAME, value);
    // Extract them before the rule scanner (which is brace-driven),
    // removing them from the CSS text so they cannot corrupt the
    // following rule's selector text.
    std::string css = css_in;
    for (;;) {
        const std::size_t at = css.find("@environment");
        if (at == std::string::npos) break;
        const std::size_t semi = css.find(';', at);
        if (semi == std::string::npos) break;
        const std::string stmt = css.substr(at, semi - at);
        css.erase(at, semi - at + 1);
        const auto open = stmt.find('(');
        const auto close = stmt.rfind(')');
        if (open == std::string::npos || close <= open) continue;
        if (stmt.find("set") == std::string::npos) continue;
        const std::string inner = stmt.substr(open + 1, close - open - 1);
        const auto comma = inner.find(',');
        if (comma == std::string::npos) continue;
        const std::string name = Trim(inner.substr(0, comma));
        const std::string value = Trim(inner.substr(comma + 1));
        if (!name.empty() && !value.empty())
            sheet->environment[name] = value;
    }
    std::size_t i = 0;
    while (i < css.size()) {
        const std::size_t open = css.find('{', i);
        if (open == std::string::npos) break;
        const std::size_t close = MatchBrace(css, open);
        if (close == std::string::npos) break;
        const std::string selector_text = Trim(css.substr(i, open - i));
        const std::string body = css.substr(open + 1, close - open - 1);
        i = close + 1;
        if (selector_text.empty()) continue;
        if (selector_text.rfind("@media", 0) == 0) {
            ParseMediaBlock(Trim(selector_text.substr(6)), body, media,
                            sheet);
            continue;
        }
        if (selector_text.rfind("@keyframes", 0) == 0) {
            // @keyframes <name> { <offset> { decls } ... } — offsets
            // are percentages or from/to; comma lists share the block.
            const std::string name = Trim(selector_text.substr(10));
            if (!name.empty()) {
                auto& stops = sheet->keyframes[name];
                std::size_t k = 0;
                while (k < body.size()) {
                    const std::size_t kopen = body.find('{', k);
                    if (kopen == std::string::npos) break;
                    const std::size_t kclose = MatchBrace(body, kopen);
                    if (kclose == std::string::npos) break;
                    const std::string offset_text =
                        Trim(body.substr(k, kopen - k));
                    const std::string kbody =
                        body.substr(kopen + 1, kclose - kopen - 1);
                    k = kclose + 1;
                    // Parse the declarations of this stop.
                    std::vector<StyleDeclaration> kdecls;
                    std::size_t d2 = 0;
                    while (d2 < kbody.size()) {
                        const std::size_t semi = kbody.find(';', d2);
                        const std::string decl = kbody.substr(
                            d2, semi == std::string::npos
                                    ? semi : semi - d2);
                        d2 = semi == std::string::npos
                            ? kbody.size() : semi + 1;
                        const std::size_t colon = decl.find(':');
                        if (colon == std::string::npos) continue;
                        auto prop = Trim(decl.substr(0, colon));
                        auto val = Trim(decl.substr(colon + 1));
                        if (!prop.empty() && !val.empty())
                            kdecls.push_back(
                                {std::move(prop), std::move(val), false});
                    }
                    if (kdecls.empty()) continue;
                    ExpandShorthands(&kdecls);
                    // One stop per comma-separated offset.
                    std::size_t o = 0;
                    while (o <= offset_text.size()) {
                        const std::size_t comma = offset_text.find(',', o);
                        const std::string tok = Trim(offset_text.substr(
                            o, comma == std::string::npos
                                   ? comma : comma - o));
                        o = comma == std::string::npos
                            ? offset_text.size() + 1 : comma + 1;
                        float offset = -1.0f;
                        if (tok == "from") offset = 0.0f;
                        else if (tok == "to") offset = 1.0f;
                        else if (!tok.empty() && tok.back() == '%') {
                            try {
                                offset = std::stof(
                                    tok.substr(0, tok.size() - 1)) /
                                    100.0f;
                            } catch (...) {
                            }
                        }
                        if (offset >= 0.0f) {
                            KeyframeStop stop;
                            stop.offset = offset;
                            stop.declarations = kdecls;
                            stops.push_back(std::move(stop));
                        }
                        if (comma == std::string::npos) break;
                    }
                }
                std::sort(stops.begin(), stops.end(),
                          [](const KeyframeStop& a, const KeyframeStop& b) {
                              return a.offset < b.offset;
                          });
            }
            continue;
        }
        // Unknown at-rules (@font-face, @keyframes, ...) — skipped
        // whole; their bodies are not style rules.
        if (selector_text[0] == '@') continue;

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
            if (!prop.empty() && !val.empty()) {
                val = SubstituteXerFunctions(val, *sheet);
                decls.push_back(
                    {std::move(prop), std::move(val), important});
            }
        }
        if (decls.empty()) continue;
        ExpandShorthands(&decls);

        for (auto& sel : ParseSelectorList(selector_text)) {
            StyleRule rule;
            rule.selector = std::move(sel);
            rule.declarations = decls;
            rule.text = selector_text;
            rule.media_query = media;
            sheet->rules.push_back(std::move(rule));
        }
    }
}

}  // namespace

StyleSheet ParseStyleSheet(const std::string& css_text,
                           CascadeOrigin origin) {
    StyleSheet sheet;
    sheet.origin = origin;
    ParseRulesInto(StripComments(css_text), "", &sheet);
    return sheet;
}


}  // namespace XER::Content::CSS
