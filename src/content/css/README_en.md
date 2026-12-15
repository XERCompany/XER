# CSS engine (`XER::UI::CSS`)

[English](README_en.md) | [Русский](README_ru.md)

Chromium-style style calculation and invalidation engine. Packaged as
`YA.DesginCSS.dll`.

## Matching

- `css_selector.*` — selector parser + representation. Compounds are
  stored right-to-left. Supported: tag, `.class`, `#id`, `*` universal,
  `[attr]`, `[attr=value]` (quoted or bare), `:focus`, `:hover`,
  `:active`, `:first-child`, `:last-child`, `:nth-child(an+b)`
  (`odd`/`even`/`2n+1`/`-n+3`); descendant and `>` combinators;
  `ParseSelectorList` for comma-separated alternatives.
- `selector_checker.*` — recursive compound matching, walking the
  ancestor chain for descendant/child combinators.
- `element_rule_collector.*` — `CollectMatchingRulesForList`: iterates a
  `RuleData` list and records matched rules.
- `css_element.h` — DOM adapter interface (`CSSElement`): tag, classes,
  id, `AttributeValue`, `IsHovered`/`IsActive`/`HasFocus`,
  `NthChildIndex`/`SiblingCount`, parent traversal.
- `css_node.h` — concrete `CSSElement` (`CSSNode`) with style
  invalidation/recalc state bits and an attribute map.

## Rule storage and cascade

- `style_rule.h` — `StyleRule` (selector + declarations + origin).
- `rule_set.*` — `RuleSet`/`RuleData` (stored in `std::deque` for pointer
  stability). Indexed by class/id/tag/universal — the key comes from the
  **right-most compound**; pseudo-features fall back to the lowest index
  rank (like `:focus` in Blink). `CollectInvalidation` additionally
  builds an ancestor-class → `InvalidationSet` index (`.c1 div.c2` keys
  `c1` → self-features `div.c2`).
- `computed_style.h` — property/value map, typed accessors, and
  `AffectedByHover/Active/Focus` flags set by the resolver.
- `style_resolver.*` — cascade in ascending order: UA < user < author →
  specificity `(id, class, tag)` → source position.
- `style_engine.*` — `StyleEngine`: active stylesheets,
  `StyleForElement`, `InvalidationSetsForClassChange` — the DOM-mutation
  entry point.
- `stylesheet_parser.*` — `ParseStyleSheet(text)`: `/* */` comments,
  `sel { prop: val; }` blocks; comma lists expand into separate rules
  sharing the declarations.

## Feature coverage (widget consumption)

Selectors: tag, class, id, universal, attribute (`[a]`, `[a=v]`),
combinators (descendant, child, sibling, adjacent), `:hover`, `:active`,
`:focus`, `:root`, `:disabled`, `:enabled`, `:checked`, `:first-child`,
`:last-child`, `:nth-child(an+b)`, `:first-of-type`, `:last-of-type`,
`:nth-of-type`, `:only-child`, `:empty`, `:not(<compound>)`.

Box model: margin (shorthand + longhands), width/height in lengths and
percentages (resolved against the containing cell), min/max-width/height,
padding (button consumption), border-color/width/style (solid, dashed,
dotted) with radius, outline-color/width/style/offset on focus,
`aspect-ratio`, `display: none`, `visibility`, `overflow` clipping,
`z-index` paint+hit order, `pointer-events: none`, `cursor`.

Colors: hex, rgb/rgba (incl. CSS Color 4 space-slash and percent
channels), hsl/hsla, hwb, color-mix, currentColor, named colors,
calc() arithmetic in lengths, custom properties var() with fallback,
!important, opacity.

Backgrounds: solid, linear-gradient and radial-gradient (deg angles,
to-side keywords, positioned stops), multi-layer box-shadow with
spread, universal box paint on every widget.

Typography: color, font-family/weight/style, font-size, letter-spacing,
line-height, text-align, text-decoration (underline, line-through),
text-transform, text-overflow ellipsis, text-shadow, text-indent,
white-space nowrap, caret-color, direction rtl, accent-color on form
controls.

Animations: transitions (opacity, background-color) with duration,
delay, transition-property scoping and timing functions — linear,
ease presets, cubic-bezier (Newton solver), steps; @keyframes with
from/to/percent stops, comma-shared offsets, the animation shorthand
and longhands, infinite and finite iteration counts, spec-correct
per-property sampling.

Media queries: min/max-width/height, orientation, aspect-ratio,
prefers-color-scheme, prefers-reduced-motion (reads the OS setting),
not/and/or composition, live re-evaluation on resize.

## XER signature extensions (not in Chromium)

- `spring([stiffness] [damping])` timing function — true damped
  harmonic oscillator physics; underdamped springs overshoot.
- `@environment set(NAME, value);` + `get(NAME)` — sheet-global
  variables (unlike element-scoped custom properties).
- `system(theme)` / `system(accent)` — OS dark/light and the Windows
  accent color as CSS values.
- `-xer-glow: <color> <radius> [intensity]` — first-class halo.
- `-xer-shimmer: <period>s` / `-xer-shimmer-color` — animated light
  sweep, wall-clock synchronized.
- `-xer-hue-shift: <deg/s>` — continuous fill hue rotation.

## Invalidation

- `invalidation_set.*` — self-features (class/tag/id/focus/whole-subtree),
  `InvalidationSet::FromSelector`.
- `pending_invalidations.h` — `PendingInvalidationsMap`: schedule/take
  per-node invalidation sets before style reads.
- `style_invalidator.*` — `StyleInvalidator::Invalidate` — DFS: nodes
  matching self-features get `needs_recalc`; `child_needs_recalc`
  propagates upward.
- `tree_scope.h` — `TreeScope`/`ScopedStyleResolver`: resolver + active
  sheets + pending invalidations for a scope.
- `document_style.*` — `DocumentStyle::UpdateStyleAndLayoutTree`:
  **push pending invalidations → recalc in document order** (the Blink
  cycle).

## Tests

`tests/media_smoke.cc` (`XER_Media_Smoke.exe`) covers: `.c1 div.c2`
matching, specificity vs tag fallback, invalidation after an ancestor
class change (only the affected descendant recalcs), stylesheet parser,
universal/pseudo/attr/nth-child selectors — 21 checks total.
