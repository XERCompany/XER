/**
 * Media query evaluation (design doc gap — @media conditional rules).
 * Supports the practical subset for desktop app UI:
 *   (min-width: Npx) (max-width: Npx) (min-height: Npx) (max-height: Npx)
 *   (prefers-color-scheme: dark|light)
 *   media types screen|all (true) / print|speech (false)
 *   combinators: "not", "and", comma-separated OR lists
 */
#pragma once

#include <cctype>
#include <cstdlib>
#include <string>
#include <string_view>

namespace XER::Content::CSS {

struct MediaEnvironment {
    float width = 0.0f;   // viewport px; 0 = unknown (min/max-width true)
    float height = 0.0f;
    bool dark = false;    // prefers-color-scheme
    bool reduced_motion = false;  // prefers-reduced-motion
};

namespace media_detail {

inline std::string LowerTrim(std::string_view s) {
    std::size_t b = 0, e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    std::string out(s.substr(b, e - b));
    for (auto& c : out)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

inline float ParsePx(std::string_view v) {
    // Lengths in media queries are almost always px; a bare number is
    // px too. pt/em are rare enough to approximate via the px digits.
    return std::strtof(std::string(v).c_str(), nullptr);
}

// Evaluates one parenthesized feature, e.g. "min-width: 600px".
inline bool EvalFeature(const std::string& feature,
                        const MediaEnvironment& env) {
    const std::size_t colon = feature.find(':');
    if (colon == std::string::npos) {
        // Bare feature name like (color) — truthy existence check;
        // color/monochrome/grid always exist in this UI context.
        return true;
    }
    const std::string name = LowerTrim(feature.substr(0, colon));
    const std::string value = LowerTrim(feature.substr(colon + 1));
    if (name == "min-width") return env.width <= 0.0f || env.width >= ParsePx(value);
    if (name == "max-width") return env.width <= 0.0f || env.width <= ParsePx(value);
    if (name == "min-height") return env.height <= 0.0f || env.height >= ParsePx(value);
    if (name == "max-height") return env.height <= 0.0f || env.height <= ParsePx(value);
    if (name == "width") return env.width > 0.0f && env.width == ParsePx(value);
    if (name == "height") return env.height > 0.0f && env.height == ParsePx(value);
    if (name == "prefers-color-scheme")
        return value == "dark" ? env.dark : !env.dark;
    if (name == "orientation") {
        // Square counts as landscape per spec edge interpretation.
        return value == "portrait"
            ? env.height > env.width
            : env.width >= env.height;
    }
    if (name == "prefers-reduced-motion")
        return value == "reduce" ? env.reduced_motion
                                 : !env.reduced_motion;
    if (name == "min-aspect-ratio" || name == "max-aspect-ratio" ||
        name == "aspect-ratio") {
        if (env.width <= 0.0f || env.height <= 0.0f) return true;
        // Value form "4/3" or a bare number.
        float rv = 0.0f;
        const auto slash = value.find('/');
        if (slash != std::string::npos) {
            const float a = ParsePx(value.substr(0, slash));
            const float b = ParsePx(value.substr(slash + 1));
            rv = b != 0.0f ? a / b : 0.0f;
        } else {
            rv = ParsePx(value);
        }
        if (rv <= 0.0f) return false;
        const float actual = env.width / env.height;
        if (name == "aspect-ratio") return actual == rv;
        if (name == "min-aspect-ratio") return actual >= rv;
        return actual <= rv;
    }
    // Unknown features never match (spec: unknown -> false, keeping the
    // whole query conservative).
    return false;
}

// Splits a query list on top-level commas (paren-aware).
inline bool EvalSingleQuery(std::string query, const MediaEnvironment& env) {
    query = LowerTrim(query);
    bool negate = false;
    if (query.rfind("not ", 0) == 0) {
        negate = true;
        query = LowerTrim(query.substr(4));
    }
    // Split on " and " at paren depth 0; evaluate each term.
    bool result = true;
    bool first_term = true;
    std::size_t pos = 0;
    while (pos <= query.size()) {
        // Find end of this term: next top-level " and " or end.
        std::size_t depth = 0, end = pos;
        while (end < query.size()) {
            const char c = query[end];
            if (c == '(') ++depth;
            else if (c == ')') --depth;
            if (depth == 0 && end + 5 <= query.size() &&
                query.compare(end, 5, " and ") == 0)
                break;
            ++end;
        }
        std::string term = LowerTrim(query.substr(pos, end - pos));
        pos = end + 5;
        if (term.empty()) break;
        bool term_ok = true;
        if (term[0] == '(') {
            term_ok = EvalFeature(
                LowerTrim(term.substr(1, term.size() - 2)), env);
        } else {
            // Media type term: screen/all match, print/speech don't.
            term_ok = term == "screen" || term == "all" ||
                      term == "only screen" || term == "only all";
            // "only screen" style leading keyword.
            if (term.rfind("only ", 0) == 0)
                term = LowerTrim(term.substr(5)),
                term_ok = term == "screen" || term == "all";
        }
        if (first_term) { result = term_ok; first_term = false; }
        else result = result && term_ok;
        if (end >= query.size()) break;
    }
    if (first_term) result = true;  // empty query — always true
    return negate ? !result : result;
}

}  // namespace media_detail

// True when the query list matches the environment: empty/whitespace
// means unconditional; commas are OR, "and" ANDs, "not" negates.
inline bool MediaQueryMatches(std::string_view query,
                              const MediaEnvironment& env) {
    const std::string q = media_detail::LowerTrim(query);
    if (q.empty()) return true;
    // OR-split on top-level commas.
    std::size_t pos = 0;
    while (pos <= q.size()) {
        std::size_t depth = 0, end = pos;
        while (end < q.size()) {
            if (q[end] == '(') ++depth;
            else if (q[end] == ')') --depth;
            else if (q[end] == ',' && depth == 0) break;
            ++end;
        }
        if (media_detail::EvalSingleQuery(q.substr(pos, end - pos), env))
            return true;
        pos = end + 1;
        if (end >= q.size()) break;
    }
    return false;
}

}  // namespace XER::Content::CSS
