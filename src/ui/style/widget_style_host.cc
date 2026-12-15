#include "style/widget_style_host.h"

#include "style/style_values.h"

#include <algorithm>
#include <cctype>
#include <typeindex>
#include <typeinfo>
#include <utility>

#include "content/css/stylesheet_parser.h"

namespace XER::UI::CSS {
namespace {

// Derives an element tag from RTTI when GetStyleTag() is empty.
// Handles MSVC names ("class XER::UI::Widgets::Button") and Itanium
// mangled names ("N3XER2UI7Widgets6ButtonE"); result is lowercased.
std::string DerivedTagFor(const Widgets::Widget& w) {
    if (const auto tag = w.GetStyleTag(); !tag.empty())
        return std::string(tag);
    static std::unordered_map<std::type_index, std::string> cache;
    const std::type_index ti{typeid(w)};
    if (const auto it = cache.find(ti); it != cache.end()) {
        return it->second;
    }
    std::string raw = typeid(w).name();
    std::string tag;
    const auto space = raw.find(' ');
    const bool msvc =
        space != std::string::npos &&
        (raw.substr(0, space) == "class" ||
         raw.substr(0, space) == "struct");
    if (msvc) {
        const auto pos = raw.rfind("::");
        tag = pos == std::string::npos ? raw.substr(space + 1)
                                       : raw.substr(pos + 2);
    } else {
        // Itanium: last <length><identifier> segment is the class name.
        std::size_t i = 0;
        while (i < raw.size()) {
            if (!std::isdigit(static_cast<unsigned char>(raw[i]))) {
                ++i;
                continue;
            }
            std::size_t n = 0;
            while (i < raw.size() &&
                   std::isdigit(static_cast<unsigned char>(raw[i]))) {
                n = n * 10 + static_cast<std::size_t>(raw[i] - '0');
                ++i;
            }
            if (n > 0 && i + n <= raw.size()) {
                tag = raw.substr(i, n);
                i += n;
            }
        }
        if (tag.empty()) tag = raw;
    }
    for (auto& c : tag) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    cache.emplace(ti, tag);
    return tag;
}

bool SameIdentity(const std::vector<std::string>& a,
                  const std::vector<std::string>& b) {
    return a == b;
}

// ── Universal CSS application ─────────────────────────────────────
// The bridge is only "connected" when computed properties drive widget
// mechanics without per-widget code. This layer maps the universal
// box/visibility properties onto the Widget base contract for every
// recalculated widget:
//   margin (+ longhands, shorthand TRBL)  -> SetMargin
//   width / height (lengths)              -> fixed extents
//   display:none / visibility:hidden      -> SetVisible(false), tracked
//     in css_hidden_ so a rule that stops matching restores visibility
//     without force-showing widgets hidden by the application itself.
// Paint-level properties (colors, fonts) stay widget-specific and are
// consumed through GetComputedStyle()/StyleValue() or the apply
// callback.
void ApplyUniversalStyle(
    Widgets::Widget& widget, const Content::CSS::ComputedStyle& style,
    std::unordered_map<Widgets::Widget*, bool>& hidden,
    std::unordered_map<Widgets::Widget*, CssBoxApplied>&
        box) {
    using Content::CSS::ComputedStyle;

    // visibility/display -> mechanics
    const std::string* display = style.Get("display");
    const std::string* visibility = style.Get("visibility");
    const bool css_wants_hidden =
        (display != nullptr && *display == "none") ||
        (visibility != nullptr &&
         (*visibility == "hidden" || *visibility == "collapse"));
    const bool tracked = hidden.count(&widget) != 0;
    if (css_wants_hidden) {
        if (widget.IsVisible()) widget.SetVisible(false);
        hidden[&widget] = true;
    } else if (tracked) {
        hidden.erase(&widget);
        if (!widget.IsVisible()) widget.SetVisible(true);
    }

    // margin: CSS order is top/right/bottom/left; EdgeInsets is
    // left/top/right/bottom.
    auto length_or = [](const std::string* v, float fallback) {
        if (v == nullptr) return fallback;
        const auto parsed = ParseLength(*v);
        return parsed.has_value() ? *parsed : fallback;
    };
    float mtop = 0.0f, mright = 0.0f, mbottom = 0.0f, mleft = 0.0f;
    bool has_margin = false;
    if (const std::string* shorthand = style.Get("margin")) {
        // whitespace-split shorthand: 1..4 values (CSS TRBL fan-out).
        std::vector<float> vals;
        std::string cur;
        for (const char ch : *shorthand) {
            if (ch == ' ' || ch == '	') {
                if (!cur.empty()) {
                    const auto v = ParseLength(cur);
                    if (v.has_value()) vals.push_back(*v);
                    cur.clear();
                }
            } else {
                cur.push_back(ch);
            }
        }
        if (!cur.empty()) {
            const auto v = ParseLength(cur);
            if (v.has_value()) vals.push_back(*v);
        }
        if (!vals.empty()) {
            mtop = vals[0];
            mright = vals.size() > 1 ? vals[1] : vals[0];
            mbottom = vals.size() > 2 ? vals[2] : vals[0];
            mleft = vals.size() > 3 ? vals[3] : mright;
            has_margin = true;
        }
    }
    if (const std::string* v = style.Get("margin-top")) {
        mtop = length_or(v, mtop);
        has_margin = true;
    }
    if (const std::string* v = style.Get("margin-right")) {
        mright = length_or(v, mright);
        has_margin = true;
    }
    if (const std::string* v = style.Get("margin-bottom")) {
        mbottom = length_or(v, mbottom);
        has_margin = true;
    }
    if (const std::string* v = style.Get("margin-left")) {
        mleft = length_or(v, mleft);
        has_margin = true;
    }
    auto& applied = box[&widget];
    if (has_margin) {
        widget.SetMargin(Layout::Insets(mleft, mtop, mright, mbottom));
        applied.margin = true;
    } else if (applied.margin) {
        // The margin rules stopped matching — reset what CSS applied.
        widget.SetMargin(Layout::Insets(0.0f, 0.0f, 0.0f, 0.0f));
        applied.margin = false;
    }

    // width/height lengths become fixed extents; percentages are
    // stored unresolved and resolve in the layout funnel.
    // Percentages resolve in the layout funnel against the containing
    // cell - the host cannot know the containing block at apply time,
    // so they are stored unresolved on the widget.
    auto percent_of = [](const std::string& v) -> float {
        if (v.empty() || v.back() != '%') return -1.0f;
        try {
            return std::stof(v.substr(0, v.size() - 1));
        } catch (...) {
            return -1.0f;
        }
    };
    if (const std::string* v = style.Get("width")) {
        if (const float pct = percent_of(*v); pct >= 0.0f) {
            widget.SetPercentWidth(pct);
            widget.SetFixedWidth(-1.0f);
            applied.width = true;
        } else if (const auto len = ParseLength(*v)) {
            widget.SetFixedWidth(*len);
            widget.SetPercentWidth(-1.0f);
            applied.width = true;
        }
    } else if (applied.width) {
        // width left the cascade — release the CSS-applied extent.
        widget.SetFixedWidth(-1.0f);
        widget.SetPercentWidth(-1.0f);
        applied.width = false;
    }
    // min/max constraints follow the same release-when-gone pattern as
    // fixed extents; clamping happens in ResolveBoundsInCell.
    if (const std::string* v = style.Get("min-width")) {
        if (const auto len = ParseLength(*v)) {
            widget.SetMinWidth(*len);
            applied.min_width = true;
        }
    } else if (applied.min_width) {
        widget.SetMinWidth(-1.0f);
        applied.min_width = false;
    }
    if (const std::string* v = style.Get("max-width")) {
        if (const auto len = ParseLength(*v)) {
            widget.SetMaxWidth(*len);
            applied.max_width = true;
        }
    } else if (applied.max_width) {
        widget.SetMaxWidth(-1.0f);
        applied.max_width = false;
    }
    if (const std::string* v = style.Get("min-height")) {
        if (const auto len = ParseLength(*v)) {
            widget.SetMinHeight(*len);
            applied.min_height = true;
        }
    } else if (applied.min_height) {
        widget.SetMinHeight(-1.0f);
        applied.min_height = false;
    }
    if (const std::string* v = style.Get("aspect-ratio")) {
        float ratio = 0.0f;
        if (*v != "auto") {
            const auto slash = v->find('/');
            try {
                if (slash != std::string::npos) {
                    const float w = std::stof(v->substr(0, slash));
                    const float h = std::stof(v->substr(slash + 1));
                    if (h > 0.0f) ratio = w / h;
                } else {
                    ratio = std::stof(*v);
                }
            } catch (...) {
            }
        }
        if (ratio > 0.0f) {
            widget.SetAspectRatio(ratio);
            applied.aspect_ratio = true;
        }
    } else if (applied.aspect_ratio) {
        widget.SetAspectRatio(0.0f);
        applied.aspect_ratio = false;
    }
    if (const std::string* v = style.Get("max-height")) {
        if (const auto len = ParseLength(*v)) {
            widget.SetMaxHeight(*len);
            applied.max_height = true;
        }
    } else if (applied.max_height) {
        widget.SetMaxHeight(-1.0f);
        applied.max_height = false;
    }
    if (const std::string* v = style.Get("height")) {
        if (const float pct = percent_of(*v); pct >= 0.0f) {
            widget.SetPercentHeight(pct);
            widget.SetFixedHeight(-1.0f);
            applied.height = true;
        } else if (const auto len = ParseLength(*v)) {
            widget.SetFixedHeight(*len);
            widget.SetPercentHeight(-1.0f);
            applied.height = true;
        }
    } else if (applied.height) {
        widget.SetFixedHeight(-1.0f);
        widget.SetPercentHeight(-1.0f);
        applied.height = false;
    }
}

}  // namespace


// The shadcn-style user-agent stylesheet — the toolkit's default
// visual identity (zinc palette, 8px radius, near-black primary in
// light, inverted in dark). Cosmetics only: no dimensions or margins,
// desktop layout owns sizing. Everything here is UA-origin, so any
// author rule wins over it; users customize by simply writing CSS.
static const char kUserAgentSheet[] = R"ua(
/* XER user-agent stylesheet: the default visual identity for every
   widget, in the spirit of a modern zinc-palette design system. It
   sits in the user-agent cascade tier, so any author or user CSS
   overrides it — the stylesheet only supplies defaults, never policy.
   Cosmetics only: no dimensions or margins, those belong to layout. */
:root {
    --xer-primary: #18181b;
    --xer-primary-fg: #fafafa;
    --xer-border: #e4e4e7;
    --xer-muted-fg: #71717a;
    --xer-ring: #18181b;
    --xer-destructive: #ef4444;
    accent-color: #18181b;
}
@media (prefers-color-scheme: dark) {
    :root {
        --xer-primary: #fafafa;
        --xer-primary-fg: #18181b;
        --xer-border: #27272a;
        --xer-muted-fg: #a1a1aa;
        --xer-ring: #d4d4d8;
        accent-color: #fafafa;
    }
}
button {
    background-color: var(--xer-primary);
    color: var(--xer-primary-fg);
    border-radius: 8px;
    font-size: 14px;
    transition: opacity 0.15s;
}
button:hover { opacity: 0.88; }
button:active { opacity: 0.76; }
button:disabled { opacity: 0.5; }
button:focus {
    outline-width: 2px;
    outline-color: var(--xer-ring);
    outline-offset: 2px;
}
textinput {
    border-width: 1px;
    border-style: solid;
    border-color: var(--xer-border);
    border-radius: 8px;
    font-size: 14px;
}
textinput:focus {
    outline-width: 2px;
    outline-color: var(--xer-ring);
    outline-offset: 1px;
}
label {
    font-size: 14px;
}
checkbox, radiobutton, switch, slider, progressbar {
    accent-color: var(--xer-primary);
}
)ua";

WidgetStyleHost::WidgetStyleHost() {
    // The shadcn UA identity applies from birth: every widget tree
    // looks like the design system before any author CSS exists.
    scope_.AppendActiveStyleSheets(Content::CSS::ParseStyleSheet(
        kUserAgentSheet, Content::CSS::CascadeOrigin::kUserAgent));
}

void WidgetStyleHost::SetStyleSheet(std::string_view css_text) {
    scope_.StyleSheets().Clear();
    // The shadcn UA sheet is always first: UA-origin rules sit below
    // every author rule in the cascade, so the application restyles
    // anything by simply writing CSS.
    scope_.AppendActiveStyleSheets(Content::CSS::ParseStyleSheet(
        kUserAgentSheet, Content::CSS::CascadeOrigin::kUserAgent));
    scope_.AppendActiveStyleSheets(
        Content::CSS::ParseStyleSheet(std::string(css_text)));
    sheets_dirty_ = true;
}

void WidgetStyleHost::AddStyleSheet(std::string_view css_text) {
    // First author sheet: make sure the UA sheet is underneath. When
    // the collection is empty the UA sheet goes in before it.
    if (scope_.StyleSheets().sheets().empty()) {
        scope_.AppendActiveStyleSheets(Content::CSS::ParseStyleSheet(
            kUserAgentSheet, Content::CSS::CascadeOrigin::kUserAgent));
    }
    scope_.AppendActiveStyleSheets(
        Content::CSS::ParseStyleSheet(std::string(css_text)));
    sheets_dirty_ = true;
}

void WidgetStyleHost::ClearStyleSheets() {
    scope_.StyleSheets().Clear();
    // Even with no author sheets the default identity remains.
    scope_.AppendActiveStyleSheets(Content::CSS::ParseStyleSheet(
        kUserAgentSheet, Content::CSS::CascadeOrigin::kUserAgent));
    sheets_dirty_ = true;
}
const std::vector<Content::CSS::KeyframeStop>*
WidgetStyleHost::FindKeyframes(const std::string& name) const {
    for (const auto& sheet : scope_.StyleSheets().sheets()) {
        const auto it = sheet.keyframes.find(name);
        if (it != sheet.keyframes.end()) return &it->second;
    }
    return nullptr;
}


void WidgetStyleHost::SetApplyCallback(
    std::function<void(Widgets::Widget&,
                       const Content::CSS::ComputedStyle&)> cb) {
    apply_ = std::move(cb);
}

std::shared_ptr<const Content::CSS::ComputedStyle>
WidgetStyleHost::StyleFor(const Widgets::Widget& widget) const {
    const auto it = mirror_.find(
        const_cast<Widgets::Widget*>(&widget));
    if (it == mirror_.end()) return nullptr;
    const auto st = last_style_.find(it->second);
    if (st == last_style_.end()) return nullptr;
    return std::make_shared<Content::CSS::ComputedStyle>(st->second);
}

void WidgetStyleHost::MarkLocalChange(MirrorNode& node) {
    node.SetNeedsStyleRecalc(Content::CSS::kLocalStyleChange);
    if (node.parent) node.parent->SetChildNeedsStyleRecalc();
}

void WidgetStyleHost::SyncWidget(
    const std::shared_ptr<Widgets::Widget>& w, MirrorNode& node) {
    auto& engine = scope_.Resolver();

    // Tag: static per type, never triggers changes.
    node.tag = DerivedTagFor(*w);

    // id.
    const std::string new_id{w->StyleId()};
    if (new_id != node.id) {
        const bool recalc =
            (!node.id.empty() && engine.IdChangedForElement(node.id)) ||
            (!new_id.empty() && engine.IdChangedForElement(new_id));
        node.id = new_id;
        if (recalc) MarkLocalChange(node);
    }

    // classes: added classes also push descendant invalidation sets
    // (design doc: PendingInvalidations::ScheduleInvalidationSetsForNode).
    const auto& want = w->StyleClasses();
    if (!SameIdentity(node.classes, want)) {
        for (const auto& c : want) {
            if (!node.HasClass(c)) {
                if (engine.ClassChangedForElement(c))
                    MarkLocalChange(node);
                scope_.Pending().ScheduleInvalidationSetsForNode(
                    &node, engine.InvalidationSetsForClassChange(c));
            }
        }
        for (const auto& c : node.classes) {
            const bool still = std::find(want.begin(), want.end(), c)
                               != want.end();
            if (!still && engine.ClassChangedForElement(c))
                MarkLocalChange(node);
        }
        node.classes = want;
    }

    // attributes: widget pairs + synthesized "disabled".
    std::map<std::string, std::string, std::less<>> want_attrs;
    for (const auto& [n, v] : w->StyleAttributes())
        want_attrs[n] = v;
    if (!w->IsEnabled()) want_attrs["disabled"] = "true";
    if (w->IsChecked()) want_attrs["checked"] = "true";
    for (const auto& [n, v] : want_attrs) {
        const auto it = node.attr_values.find(n);
        if (it == node.attr_values.end() || it->second != v) {
            if (engine.AttributeChangedForElement(n))
                MarkLocalChange(node);
        }
    }
    for (const auto& [n, v] : node.attr_values) {
        if (want_attrs.find(n) == want_attrs.end() &&
            engine.AttributeChangedForElement(n))
            MarkLocalChange(node);
    }
    node.attr_values = std::move(want_attrs);
    node.attributes.clear();
    for (const auto& [n, v] : node.attr_values)
        node.attributes.push_back(n);

    // pseudo-state changes (design doc: hover/active recalc only when
    // the current computed style has the matching AffectedBy* flag).
    if (node.focused != w->IsFocused()) {
        node.focused = w->IsFocused();
        if (engine.FocusedChangedForElement()) MarkLocalChange(node);
    }
    if (node.hovered != w->IsHovered()) {
        node.hovered = w->IsHovered();
        const auto it = last_style_.find(&node);
        if (it != last_style_.end() &&
            engine.PseudoStateChangedForElement(it->second, "hover"))
            MarkLocalChange(node);
    }
    if (node.active != w->IsActive()) {
        node.active = w->IsActive();
        const auto it = last_style_.find(&node);
        if (it != last_style_.end() &&
            engine.PseudoStateChangedForElement(it->second, "active"))
            MarkLocalChange(node);
    }

    // inline declarations (style="..." equivalent).
    std::vector<Content::CSS::StyleDeclaration> decls;
    decls.reserve(w->InlineStyle().size());
    for (const auto& [p, v] : w->InlineStyle())
        decls.push_back({p, v});
    if (decls.size() != node.inline_declarations.size() ||
        !std::equal(decls.begin(), decls.end(),
                    node.inline_declarations.begin(),
                    [](const auto& a, const auto& b) {
                        return a.property == b.property &&
                               a.value == b.value;
                    })) {
        node.inline_declarations = std::move(decls);
        MarkLocalChange(node);
    }

    // children: reuse mirrors while the ordered widget sequence
    // matches; any divergence rebuilds this level (reused nodes keep
    // their identity/history, new nodes arrive with kReattach).
    const auto& kids = w->GetChildren();
    bool same = kids.size() == node.children.size();
    if (same) {
        for (std::size_t i = 0; i < kids.size(); ++i) {
            const auto it = widget_of_.find(node.children[i].get());
            if (it == widget_of_.end() ||
                it->second != kids[i].get()) {
                same = false;
                break;
            }
        }
    }
    if (same) {
        for (std::size_t i = 0; i < kids.size(); ++i)
            SyncWidget(kids[i], *node.children[i]);
        return;
    }
    // Reparenting: detach each old child keyed by its widget so a
    // reordered/re-added widget keeps its mirror (style history,
    // invalidation bits). Leftovers are removed subtrees.
    std::unordered_map<Widgets::Widget*, std::unique_ptr<MirrorNode>>
        detached;
    for (auto& old : node.children) {
        const auto it = widget_of_.find(old.get());
        if (it != widget_of_.end())
            detached.emplace(it->second, std::move(old));
    }
    node.children.clear();
    node.SetNeedsStyleRecalc(Content::CSS::kSubtreeStyleChange);
    for (const auto& kid : kids) {
        std::unique_ptr<MirrorNode> child;
        if (const auto it = detached.find(kid.get());
            it != detached.end()) {
            child = std::move(it->second);
            detached.erase(it);
            child->parent = &node;
        } else {
            child = std::make_unique<MirrorNode>();
            child->parent = &node;
            child->SetNeedsStyleRecalc(Content::CSS::kReattach);
            widget_of_[child.get()] = kid.get();
            mirror_[kid.get()] = child.get();
        }
        MirrorNode* raw = child.get();
        node.children.push_back(std::move(child));
        SyncWidget(kid, *raw);
    }
    // Whatever stayed detached is a removed subtree — drop its maps.
    for (auto& [w, dead] : detached) {
        std::vector<MirrorNode*> stack{dead.get()};
        while (!stack.empty()) {
            MirrorNode* mn = stack.back();
            stack.pop_back();
            const auto it = widget_of_.find(mn);
            if (it != widget_of_.end()) {
                // Erase mirror_ only when it still points at the dead
                // node — the widget may already own a fresh mirror
                // elsewhere (cross-parent reparent processed early).
                const auto mit = mirror_.find(it->second);
                if (mit != mirror_.end() && mit->second == mn)
                    mirror_.erase(mit);
                widget_of_.erase(it);
            }
            last_style_.erase(mn);
            for (auto& c : mn->children) stack.push_back(c.get());
        }
    }
}

int WidgetStyleHost::Update(const std::shared_ptr<Widgets::Widget>& root) {
    if (!root) return 0;
    if (!root_mirror_ || widget_of_.count(root_mirror_.get()) == 0 ||
        widget_of_[root_mirror_.get()] != root.get() ||
        sheets_dirty_) {
        mirror_.clear();
        widget_of_.clear();
        last_style_.clear();
        root_mirror_ = std::make_unique<MirrorNode>();
        widget_of_[root_mirror_.get()] = root.get();
        root_mirror_->SetNeedsStyleRecalc(Content::CSS::kReattach);
        mirror_[root.get()] = root_mirror_.get();
        scope_.SetRoot(root_mirror_.get());
        scope_.Pending().Clear();
        sheets_dirty_ = false;
    }
    SyncWidget(root, *root_mirror_);

    std::vector<std::pair<Content::CSS::CSSNode*,
                          Content::CSS::ComputedStyle>>
        out;
    doc_.UpdateStyleAndLayoutTree(&out);
    for (auto& [node, style] : out) {
        auto cs = std::make_shared<Content::CSS::ComputedStyle>(style);
        const auto it = widget_of_.find(node);
        if (it != widget_of_.end() && it->second) {
            it->second->SetComputedStyle(cs);
            ApplyUniversalStyle(*it->second, *cs, css_hidden_, css_box_);
            if (apply_) apply_(*it->second, *cs);
        }
        last_style_[node] = std::move(style);
    }
    return static_cast<int>(out.size());
}

}  // namespace XER::UI::CSS
