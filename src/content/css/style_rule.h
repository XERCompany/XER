/**
 * StyleRule / StyleSheet / RuleData (design doc): a rule is a selector
 * plus declarations; RuleData carries the rule's position/specificity
 * for cascade ordering inside RuleSet maps.
 */
#pragma once

#include <map>
#include <string>
#include <vector>

#include "content/css/css_selector.h"
#include "content/css/style_rule_fwd.h"

namespace XER::Content::CSS {

struct StyleRule {
    Selector selector;
    std::vector<StyleDeclaration> declarations;
    std::string text;  // original selector text (diagnostics)
    // @media guard — empty means unconditional. Nested blocks compose
    // with " and ". Evaluated against the scope's MediaEnvironment at
    // RuleSet compile time (non-matching rules are not added at all).
    std::string media_query;
};

enum class CascadeOrigin : std::uint8_t { kUserAgent, kUser, kAuthor };

struct KeyframeStop {
    float offset = 0.0f;  // 0..1 — from=0, to=1, percentages /100
    std::vector<StyleDeclaration> declarations;
};

struct StyleSheet {
    CascadeOrigin origin = CascadeOrigin::kAuthor;
    std::vector<StyleRule> rules;
    // @keyframes tables by animation name; stops sorted by offset.
    std::map<std::string, std::vector<KeyframeStop>> keyframes;
    // XER @environment: sheet-global named values set through
    // "@environment set(NAME, value);" and substituted wherever a
    // declaration value uses get(NAME). Unlike CSS custom properties
    // these are globals — not element-scoped inheritance.
    std::map<std::string, std::string> environment;
};

// RuleData: rule + where it sits in the cascade.
struct RuleData {
    const StyleRule* rule = nullptr;
    CascadeOrigin origin = CascadeOrigin::kAuthor;
    int position = 0;        // source order
    int specificity = 0;     // (id,class,tag) packed: id<<16|cls<<8|tag
};

// Packs (ids, classes, tags) into the doc's specificity tuple.
inline int Specificity(int ids, int classes, int tags) {
    return (ids << 16) | (classes << 8) | tags;
}

}  // namespace XER::Content::CSS
