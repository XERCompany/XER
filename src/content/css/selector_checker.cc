#include "content/css/selector_checker.h"

namespace XER::Content::CSS {

bool SelectorChecker::Match(const SelectorCheckingContext& ctx) {
    if (!ctx.element || !ctx.selector ||
        ctx.selector->compounds.empty())
        return false;
    return MatchSelector(*ctx.element, *ctx.selector, 0,
                         ctx.nth_cache);
}

bool SelectorChecker::CheckOne(const CSSElement& el,
                               const CompoundSelector& compound,
                               NthIndexCache* nth_cache) {
    return compound.Matches(el, nth_cache);
}

bool SelectorChecker::MatchSelector(const CSSElement& el,
                                    const Selector& sel,
                                    std::size_t index,
                                    NthIndexCache* nth_cache) {
    return MatchSelectorImpl(el, sel, index, nth_cache, nullptr);
}

bool SelectorChecker::MatchSelectorImpl(
    const CSSElement& el, const Selector& sel, std::size_t index,
    NthIndexCache* nth_cache, std::uint8_t* ignored) {
    if (index >= sel.compounds.size()) return false;
    const CompoundSelector& comp = sel.compounds[index];
    if (!comp.Matches(el, nth_cache, ignored)) return false;
    if (index + 1 == sel.compounds.size()) return true;
    // compounds[index+1].combinator describes how index relates to the
    // element's side — recurse up.
    return MatchAncestor(el, sel, index + 1, nth_cache, ignored);
}

bool SelectorChecker::MatchIgnoringDynamicPseudos(
    const SelectorCheckingContext& ctx, std::uint8_t* ignored) {
    if (!ctx.element || !ctx.selector ||
        ctx.selector->compounds.empty())
        return false;
    return MatchSelectorImpl(*ctx.element, *ctx.selector, 0,
                             ctx.nth_cache, ignored);
}

bool SelectorChecker::MatchAncestor(const CSSElement& el,
                                    const Selector& sel,
                                    std::size_t index,
                                    NthIndexCache* nth_cache,
                                    std::uint8_t* ignored) {
    const auto comb = sel.compounds[index].combinator;
    const auto continue_up = [&](const CSSElement& matched) {
        return index + 1 == sel.compounds.size() ||
               MatchAncestor(matched, sel, index + 1, nth_cache, ignored);
    };
    if (comb == CompoundSelector::Combinator::kChild) {
        const CSSElement* p = el.Parent();
        if (!p) return false;
        return sel.compounds[index].Matches(*p, nth_cache, ignored) &&
               continue_up(*p);
    }
    if (comb == CompoundSelector::Combinator::kAdjacentSibling) {
        // '+' — only the immediately preceding sibling may match.
        const CSSElement* sib = el.PreviousSibling();
        return sib &&
               sel.compounds[index].Matches(*sib, nth_cache, ignored) &&
               continue_up(*sib);
    }
    if (comb == CompoundSelector::Combinator::kSibling) {
        // '~' — any preceding sibling may match.
        for (const CSSElement* sib = el.PreviousSibling(); sib;
             sib = sib->PreviousSibling()) {
            if (sel.compounds[index].Matches(*sib, nth_cache, ignored) &&
                continue_up(*sib))
                return true;
        }
        return false;
    }
    // Descendant: any ancestor may match. Design doc: the walk is
    // fast-rejected through the bloom filter — when a required
    // feature's bits are absent from the whole ancestor chain, no
    // ancestor can match this compound. (Not applied to sibling
    // combinators: a sibling's own features are not part of the
    // ancestor bloom.)
    const std::uint64_t required = sel.compounds[index].RequiredBloom();
    if (required != 0 &&
        (el.AncestorBloom() & required) != required)
        return false;
    for (const CSSElement* p = el.Parent(); p; p = p->Parent()) {
        if (sel.compounds[index].Matches(*p, nth_cache, ignored) &&
            continue_up(*p))
            return true;
    }
    return false;
}

}  // namespace XER::Content::CSS
