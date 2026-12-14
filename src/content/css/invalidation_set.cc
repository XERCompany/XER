#include "content/css/invalidation_set.h"

#include "content/css/css_selector.h"

namespace XER::Content::CSS {

bool InvalidationSet::Matches(const CSSElement& el) const {
    if (focus_only_ && !el.IsFocused()) return false;
    bool any = false;
    for (const auto& c : classes_) if (el.HasClass(c)) any = true;
    for (const auto& t : tags_) if (el.TagName() == t) any = true;
    for (const auto& i : ids_) if (el.Id() == i) any = true;
    for (const auto& a : attributes_) if (el.HasAttribute(a)) any = true;
    if (classes_.empty() && tags_.empty() && ids_.empty() &&
        attributes_.empty())
        return whole_subtree_;
    return any || whole_subtree_;
}

InvalidationSet InvalidationSet::FromSelector(
    const Selector& sel, int* ancestor_key_class_index) {
    AncestorKey key;
    InvalidationSet set = FromSelector(sel, &key);
    if (ancestor_key_class_index)
        *ancestor_key_class_index =
            key.type == AncestorKey::Type::kClass ? 1 : -1;
    return set;
}

InvalidationSet InvalidationSet::FromSelector(
    const Selector& sel, AncestorKey* key) {
    InvalidationSet set;
    if (key) *key = {};
    if (sel.compounds.empty()) return set;
    // Right-most compound (index 0) → self features. Design doc: "We
    // won't invalidate all div descendants, as class c2 is more
    // specific" — features are prioritized: id/class/attribute win
    // over tag names, and :focus is a fallback only when the compound
    // has nothing better (".c1 :focus" invalidates only the focused
    // descendant instead of the whole subtree).
    bool has_strong = false;
    bool has_focus = false;
    std::string tag_fallback;
    for (const auto& s : sel.compounds[0].simples) {
        switch (s.type) {
            case SimpleSelector::Type::kClass:
                set.AddClass(s.value); has_strong = true; break;
            case SimpleSelector::Type::kId:
                set.AddId(s.value); has_strong = true; break;
            case SimpleSelector::Type::kAttribute:
                set.AddAttribute(s.value); has_strong = true; break;
            // State pseudos compile to the same invalidation features
            // as their backing attributes — hosts synthesize those
            // attributes, so a state flip already flows through the
            // attribute-change path.
            case SimpleSelector::Type::kDisabled:
            case SimpleSelector::Type::kEnabled:
                set.AddAttribute("disabled"); has_strong = true; break;
            case SimpleSelector::Type::kChecked:
                set.AddAttribute("checked"); has_strong = true; break;
            case SimpleSelector::Type::kTag:
                tag_fallback = s.value; break;
            case SimpleSelector::Type::kFocus:
                has_focus = true; break;
            default: break;
        }
    }
    if (!has_strong && !tag_fallback.empty()) {
        // Tag-only compound: the tag is the best feature available.
        set.AddTag(std::move(tag_fallback));
    }
    if (has_focus && !has_strong && tag_fallback.empty()) {
        // :focus fallback — only when the compound offers nothing
        // better to key on.
        set.SetFocusOnly();
    }
    // Left compounds → ancestor key + combinator semantics. Descendant
    // and child combinators produce descendant invalidation; sibling
    // combinators mark the set as sibling-invalidating (design doc).
    const auto pick = [](const CompoundSelector& comp,
                         SimpleSelector::Type type) -> std::string {
        for (const auto& s : comp.simples)
            if (s.type == type) return s.value;
        return {};
    };
    for (std::size_t i = 1; i < sel.compounds.size(); ++i) {
        const auto& comp = sel.compounds[i];
        // Combinator scan is independent of the key output — a null
        // key must not suppress sibling-set marking.
        if (comp.combinator == CompoundSelector::Combinator::kSibling ||
            comp.combinator == CompoundSelector::Combinator::kAdjacentSibling)
            set.SetInvalidatesSiblings();
        if (!key || key->type != AncestorKey::Type::kNone) continue;
        if (std::string v = pick(comp, SimpleSelector::Type::kClass); !v.empty()) {
            key->type = AncestorKey::Type::kClass; key->value = std::move(v);
        } else if (std::string v = pick(comp, SimpleSelector::Type::kId); !v.empty()) {
            key->type = AncestorKey::Type::kId; key->value = std::move(v);
        } else if (std::string v = pick(comp, SimpleSelector::Type::kTag); !v.empty()) {
            key->type = AncestorKey::Type::kTag; key->value = std::move(v);
        } else if (std::string v = pick(comp, SimpleSelector::Type::kAttribute); !v.empty()) {
            key->type = AncestorKey::Type::kAttribute; key->value = std::move(v);
        }
    }
    if (sel.compounds.size() == 1) set.SetWholeSubtree();
    return set;
}

}  // namespace XER::Content::CSS
