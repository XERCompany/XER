/**
 * ComputedStyle — the resolved property set for an element (design doc:
 * produced by StyleResolver::ResolveStyle after matched rules cascade,
 * then combined with inline style and inherited parent values).
 * Properties are stored name->value; host code reads typed accessors.
 */
#pragma once

#include <map>
#include <string>
#include <vector>

#include "content/css/style_rule_fwd.h"

namespace XER::Content::CSS {

// Properties that inherit from the parent's computed style when the
// element's own style does not set them (design doc: "combined with
// inline style and parent style to get computed-style").
inline bool IsInheritedProperty(std::string_view property) {
    // Custom properties are ALWAYS inherited — that is what makes
    // var(--x) cascade down the tree.
    if (property.starts_with("--")) return true;
    // Text/font/color family — the usual inherited set.
    return property == "color" || property.starts_with("font") ||
           property.starts_with("text") || property == "line-height" ||
           property == "letter-spacing" || property == "visibility" ||
           property == "direction" || property == "white-space" ||
           property == "cursor" || property == "quotes";
}

class ComputedStyle {
public:
    void Set(std::string property, std::string value) {
        values_[std::move(property)] = std::move(value);
    }
    const std::string* Get(const std::string& property) const {
        const auto it = values_.find(property);
        return it == values_.end() ? nullptr : &it->second;
    }
    bool empty() const { return values_.empty(); }
    const std::map<std::string, std::string>& values() const {
        return values_;
    }

    // Design doc: inline declarations win over every matched rule —
    // applied last in the cascade. !important inline declarations form
    // the topmost tier: ApplyInlineImportant runs after everything.
    void ApplyInline(const std::vector<StyleDeclaration>& decls) {
        for (const auto& d : decls)
            if (!d.important) Set(d.property, d.value);
    }
    void ApplyInlineImportant(const std::vector<StyleDeclaration>& decls) {
        for (const auto& d : decls)
            if (d.important) Set(d.property, d.value);
    }

    // Design doc: inherited properties fall back to the parent's
    // computed value when the cascade set nothing.
    void InheritFrom(const ComputedStyle& parent) {
        for (const auto& [prop, value] : parent.values_) {
            if (!IsInheritedProperty(prop)) continue;
            if (values_.find(prop) == values_.end())
                values_.emplace(prop, value);
        }
    }

    // CSS custom properties: resolve var(--name[, fallback]) references
    // in every non-custom value against the computed --* properties of
    // this style. Runs after inheritance so inherited variables are
    // visible. Cycles stop expanding after a bounded number of passes
    // rather than looping forever.
    void ResolveVariables() {
        for (int pass = 0; pass < 8; ++pass) {
            bool expanded_any = false;
            for (auto& [prop, value] : values_) {
                if (prop.starts_with("--")) continue;
                std::string out;
                bool expanded = false;
                for (std::size_t i = 0; i < value.size();) {
                    if (value.compare(i, 4, "var(") != 0) {
                        out += value[i++];
                        continue;
                    }
                    const std::size_t close = value.find(')', i + 4);
                    if (close == std::string::npos) {
                        out += value.substr(i);
                        break;
                    }
                    std::string inner = value.substr(i + 4, close - i - 4);
                    const std::size_t comma = inner.find(',');
                    const std::string name =
                        comma == std::string::npos
                            ? inner : inner.substr(0, comma);
                    std::string fallback =
                        comma == std::string::npos
                            ? std::string() : inner.substr(comma + 1);
                    const auto trim = [](std::string s) {
                        const auto b = s.find_first_not_of(" 	");
                        const auto e = s.find_last_not_of(" 	");
                        return b == std::string::npos
                            ? std::string() : s.substr(b, e - b + 1);
                    };
                    const std::string key = trim(name);
                    std::string replacement;
                    bool resolved = false;
                    if (const std::string* v = Get(key)) {
                        replacement = *v;
                        resolved = true;
                    } else if (!fallback.empty()) {
                        replacement = trim(fallback);
                        resolved = true;
                    }
                    if (resolved) {
                        out += replacement;
                        expanded = true;
                    } else {
                        out += value.substr(i, close - i + 1);
                    }
                    i = close + 1;
                }
                if (expanded) {
                    value = out;
                    expanded_any = true;
                }
            }
            if (!expanded_any) break;
        }
    }

    // Design doc: AffectedBy* flags — pseudo-state rules that matched;
    // hover/active changes only recalc elements with these set.
    void SetAffectedByHover(bool v) { affected_by_hover_ = v; }
    void SetAffectedByActive(bool v) { affected_by_active_ = v; }
    void SetAffectedByFocus(bool v) { affected_by_focus_ = v; }
    bool AffectedByHover() const { return affected_by_hover_; }
    bool AffectedByActive() const { return affected_by_active_; }
    bool AffectedByFocus() const { return affected_by_focus_; }

private:
    std::map<std::string, std::string> values_;
    bool affected_by_hover_ = false;
    bool affected_by_active_ = false;
    bool affected_by_focus_ = false;
};

}  // namespace XER::Content::CSS
