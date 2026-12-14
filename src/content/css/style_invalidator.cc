#include "content/css/style_invalidator.h"

#include <iterator>

namespace XER::Content::CSS {

bool StyleInvalidator::Invalidate(CSSNode& root,
                                  PendingInvalidations& pending,
                                  std::vector<InvalidationSet> inherited) {
    auto sets = pending.Take(&root);
    sets.insert(sets.end(),
                std::make_move_iterator(inherited.begin()),
                std::make_move_iterator(inherited.end()));
    root.needs_invalidation = true;
    InvalidateSubtree(root, sets, pending);
    return root.needs_recalc || root.child_needs_recalc;
}

std::vector<InvalidationSet> StyleInvalidator::InvalidateSubtree(
    CSSNode& node, std::vector<InvalidationSet> active_sets,
    PendingInvalidations& pending) {
    // Design doc: pushing the pending invalidations — depth-first.
    // Each node's own pending sets join the active list for its
    // subtree. Sets split by combinator origin:
    //  - descendant sets (from "a b" / "a > b") apply to all
    //    descendants of the node they were scheduled on;
    //  - sibling sets (from "a ~ b" / "a + b") apply to the FOLLOWING
    //    siblings of that node, then descend into their subtrees.
    auto own = pending.Take(&node);
    std::vector<InvalidationSet> introduced_sibling_sets;
    for (auto& set : own) {
        if (set.invalidates_siblings())
            introduced_sibling_sets.push_back(set);
        else
            active_sets.push_back(std::move(set));
    }
    if (active_sets.empty() && introduced_sibling_sets.empty() &&
        node.children.empty())
        return introduced_sibling_sets;

    bool child_marked = false;
    // Sibling sets introduced by children already processed — active
    // for the remaining children and their subtrees.
    std::vector<InvalidationSet> sibling_carry;
    for (auto& child : node.children) {
        // Effective sets for this child: ancestor-descendant sets plus
        // sibling sets activated by earlier siblings.
        std::vector<InvalidationSet> effective = active_sets;
        effective.insert(effective.end(), sibling_carry.begin(),
                         sibling_carry.end());
        bool any = false;
        for (const auto& set : effective) {
            if (set.whole_subtree() || set.Matches(*child)) {
                child->needs_recalc = true;
                any = true;
            }
        }
        (void)any;
        auto introduced = InvalidateSubtree(*child, effective, pending);
        sibling_carry.insert(sibling_carry.end(), introduced.begin(),
                             introduced.end());
        if (child->needs_recalc || child->child_needs_recalc)
            child_marked = true;
    }
    node.child_needs_recalc = child_marked;
    return introduced_sibling_sets;
}

}  // namespace XER::Content::CSS
