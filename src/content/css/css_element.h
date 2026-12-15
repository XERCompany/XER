/**
 * CSSElement — minimal DOM surface the style engine needs (design doc:
 * SelectorChecker reads tag/id/classes/attributes and ancestors; the
 * host's real nodes adapt to this interface).
 */
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace XER::Content::CSS {

class CSSElement {
public:
    virtual ~CSSElement() = default;
    virtual std::string_view TagName() const = 0;
    virtual std::string_view Id() const = 0;
    virtual bool HasClass(std::string_view name) const = 0;
    virtual bool HasAttribute(std::string_view name) const = 0;
    // Attribute value lookup for [attr=v]; default = HasAttribute.
    virtual std::string_view AttributeValue(
        std::string_view /*name*/) const { return {}; }
    virtual const CSSElement* Parent() const = 0;
    // Preceding sibling for ~/+ combinators; null when unknown/none.
    virtual const CSSElement* PreviousSibling() const { return nullptr; }

    // User-action state (design doc: changes recalc only elements with
    // AffectedBy* flags on their ComputedStyle).
    virtual bool IsFocused() const { return false; }
    virtual bool IsHovered() const { return false; }
    virtual bool IsActive() const { return false; }

    // Structural indices for :nth-child etc; 0-based; -1 = unknown.
    virtual int NthChildIndex() const { return -1; }
    virtual int SiblingCount() const { return -1; }
    // Of-type indices for :first-of-type/:nth-of-type; -1 = unknown.
    virtual int NthOfTypeIndex() const { return -1; }
    virtual int OfTypeCount() const { return -1; }
    // Child element count for :empty; -1 = unknown.
    virtual int ChildCount() const { return -1; }

    // Bloom filter of this element's own features ORed with every
    // ancestor's features (design doc: ancestor chains are fast-rejected
    // through the bloom filter — a required ancestor feature whose bit
    // is absent cannot match anywhere up the chain). Default all-ones:
    // conservative, never rejects.
    virtual std::uint64_t AncestorBloom() const { return ~0ULL; }

    // This element's own feature bits (tag/id/classes/attributes).
    virtual std::uint64_t OwnBloom() const { return ~0ULL; }
};

// Bloom bit for a feature string: two bits in a 64-bit filter.
inline std::uint64_t BloomBits(std::string_view feature) {
    // FNV-1a.
    std::uint64_t h = 14695981039346656037ULL;
    for (char c : feature) {
        h ^= static_cast<unsigned char>(c);
        h *= 1099511628211ULL;
    }
    return (1ULL << (h & 63)) | (1ULL << ((h >> 6) & 63));
}

}  // namespace XER::Content::CSS
