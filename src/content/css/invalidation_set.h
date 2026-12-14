/**
 * InvalidationSet — collected from a selector's compounds; describes
 * which descendants must recalc style when a feature changes on an
 * ancestor (design doc: ".c1 div.c2" → set keyed by class c1 that
 * invalidates descendants with class c2).
 */
#pragma once

#include <string>
#include <vector>

#include "content/css/css_element.h"

namespace XER::Content::CSS {

class InvalidationSet {
public:
    // Features this set matches on the element ITSELF (self-side).
    void AddClass(std::string cls) { classes_.push_back(std::move(cls)); }
    void AddTag(std::string tag) { tags_.push_back(std::move(tag)); }
    void AddId(std::string id) { ids_.push_back(std::move(id)); }
    void AddAttribute(std::string attr) { attributes_.push_back(std::move(attr)); }
    void SetWholeSubtree() { whole_subtree_ = true; }
    void SetFocusOnly() { focus_only_ = true; }
    // Design doc: sibling combinators (~ / +) produce sets that apply
    // to following siblings of the changed node instead of its
    // descendants.
    void SetInvalidatesSiblings() { invalidates_siblings_ = true; }

    // Does this set's self-features match |el|? (c2-side matching.)
    bool Matches(const CSSElement& el) const;

    const std::vector<std::string>& classes() const { return classes_; }
    const std::vector<std::string>& tags() const { return tags_; }
    const std::vector<std::string>& ids() const { return ids_; }
    const std::vector<std::string>& attributes() const { return attributes_; }
    bool whole_subtree() const { return whole_subtree_; }
    bool focus_only() const { return focus_only_; }
    bool invalidates_siblings() const { return invalidates_siblings_; }

    // Ancestor feature key of one invalidation set: the first feature
    // found in a left-hand compound, in class > id > tag > attribute
    // priority order.
    struct AncestorKey {
        enum class Type : std::uint8_t { kNone, kClass, kId, kTag, kAttribute };
        Type type = Type::kNone;
        std::string value;
    };

    // Builds a set from a parsed selector: right-most compound becomes
    // self-features; left compounds contribute the ancestor key.
    static InvalidationSet FromSelector(const struct Selector& sel,
                                        int* ancestor_key_class_index);
    // Same, but reports the full typed ancestor key.
    static InvalidationSet FromSelector(const struct Selector& sel,
                                        AncestorKey* key);

private:
    std::vector<std::string> classes_;
    std::vector<std::string> tags_;
    std::vector<std::string> ids_;
    std::vector<std::string> attributes_;
    bool whole_subtree_ = false;
    bool focus_only_ = false;
    bool invalidates_siblings_ = false;
};

}  // namespace XER::Content::CSS
