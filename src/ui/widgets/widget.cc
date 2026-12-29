#include "widget.h"

#include <algorithm>

#include "content/css/computed_style.h"
#include "layout/flex.h"
#include "rendering/renderer.h"
#include "theme/tokens.h"
#include "widget_tree.h"

namespace XER::UI::Widgets {
namespace {

// Process-wide layout-time measurer (see SetTextMeasureTarget in
// widget.h). A plain pointer, not std::function — the host hands over
// the live renderer and must clear the slot before the renderer dies.
const Rendering::Renderer* g_text_measure_target = nullptr;

}  // namespace

void SetTextMeasureTarget(const Rendering::Renderer* renderer) {
    g_text_measure_target = renderer;
}

const Rendering::Renderer* GetTextMeasureTarget() {
    return g_text_measure_target;
}

void Widget::Layout(const Layout::Rect& bounds, const Theme::Tokens& tokens) {
    cached_tokens_ = tokens;
    Layout(bounds);
}

void Widget::SetVisible(bool visible) {
    if (visible_ == visible) {
        return;
    }
    visible_ = visible;
    if (!visible_) {
        ClearSubtreeInteractionState();
    }
    Invalidate();
}

bool Widget::IsVisible() const {
    return visible_;
}

void Widget::SetEnabled(bool enabled) {
    if (enabled_ == enabled) {
        return;
    }
    enabled_ = enabled;
    if (!enabled_) {
        ClearSubtreeInteractionState();
    }
    Invalidate();
}

bool Widget::IsEnabled() const {
    return enabled_;
}

void Widget::SetFocusable(bool focusable) {
    if (focusable_ == focusable) {
        return;
    }
    focusable_ = focusable;
    if (!focusable_) {
        focused_ = false;
        focus_reason_ = FocusReason::kProgrammatic;
    }
    Invalidate();
}

bool Widget::IsFocusable() const {
    return focusable_;
}

void Widget::SetFocused(bool focused) {
    // The legacy entry point: direct callers are by definition
    // programmatic focus (a mouse click reaches focus only through
    // WidgetTree, which passes kPointer explicitly).
    SetFocused(focused, FocusReason::kProgrammatic);
}

void Widget::SetFocused(bool focused, FocusReason reason) {
    const bool next = focused && focusable_ && visible_ && enabled_;
    const FocusReason next_reason =
        next ? reason : FocusReason::kProgrammatic;
    if (focused_ == next && focus_reason_ == next_reason) {
        return;
    }
    focused_ = next;
    focus_reason_ = next_reason;
    Invalidate();
}

bool Widget::IsFocused() const {
    return focused_;
}

bool Widget::IsFocusRingVisible() const {
    // views parity: the ring is a keyboard affordance — pointer-originated
    // focus keeps the focused flag (keys still reach the widget) without
    // painting the ring.
    return focused_ && focus_reason_ != FocusReason::kPointer;
}

void Widget::SetHovered(bool hovered) {
    if (hovered_ == hovered) {
        return;
    }
    hovered_ = hovered;
    Invalidate();
}

bool Widget::IsHovered() const {
    return hovered_;
}

void Widget::SetActive(bool active) {
    if (active_ == active) {
        return;
    }
    active_ = active;
    Invalidate();
}

// ── CSS style identity ────────────────────────────────────────────

void Widget::SetStyleId(std::string id) {
    if (style_id_ == id) {
        return;
    }
    style_id_ = std::move(id);
    Invalidate();
}

void Widget::AddStyleClass(std::string cls) {
    if (HasStyleClass(cls)) {
        return;
    }
    style_classes_.push_back(std::move(cls));
    Invalidate();
}

void Widget::RemoveStyleClass(std::string_view cls) {
    const auto it = std::find(style_classes_.begin(),
                              style_classes_.end(), cls);
    if (it == style_classes_.end()) {
        return;
    }
    style_classes_.erase(it);
    Invalidate();
}

bool Widget::HasStyleClass(std::string_view cls) const {
    return std::find(style_classes_.begin(), style_classes_.end(), cls)
           != style_classes_.end();
}

void Widget::SetStyleAttribute(std::string name, std::string value) {
    for (auto& [n, v] : style_attributes_) {
        if (n == name) {
            if (v == value) return;
            v = std::move(value);
            Invalidate();
            return;
        }
    }
    style_attributes_.emplace_back(std::move(name), std::move(value));
    Invalidate();
}

void Widget::SetInlineStyle(std::string property, std::string value) {
    for (auto& [p, v] : inline_style_) {
        if (p == property) {
            if (v == value) return;
            v = std::move(value);
            Invalidate();
            return;
        }
    }
    inline_style_.emplace_back(std::move(property), std::move(value));
    Invalidate();
}

void Widget::SetComputedStyle(
    std::shared_ptr<const Content::CSS::ComputedStyle> style) {
    computed_style_ = std::move(style);
    Invalidate();
}

const std::string* Widget::StyleValue(std::string_view property) const {
    if (!computed_style_) return nullptr;
    return computed_style_->Get(std::string(property));
}

void Widget::SetTooltip(std::string text) {
    if (tooltip_text_ == text) {
        return;
    }
    tooltip_text_ = std::move(text);
    // If this widget is being hovered, the tree re-evaluates on next Tick.
}

void Widget::SetTextDirection(TextDirection direction) {
    text_direction_ = direction;
}

TextDirection Widget::EffectiveTextDirection() const {
    // Each lock() keeps that ancestor alive for the duration of its check.
    for (const Widget* w = this; w != nullptr;) {
        if (w->text_direction_ != TextDirection::Inherit) {
            return w->text_direction_;
        }
        const auto parent = w->parent_.lock();
        w = parent.get();
    }
    return TextDirection::Ltr;
}

bool Widget::IsEffectivelyVisible() const {
    if (!visible_) {
        return false;
    }
    // Each lock() keeps that ancestor alive for the duration of its check.
    for (std::shared_ptr<Widget> p = parent_.lock(); p != nullptr;
         p = p->parent_.lock()) {
        if (!p->visible_) {
            return false;
        }
    }
    return true;
}

void Widget::SetClipsChildren(bool clips) {
    clips_children_ = clips;
}

bool Widget::ClipsChildren() const {
    return clips_children_;
}

void Widget::SetVisibleRect(const Layout::Rect& rect) {
    visible_rect_ = rect;
    has_visible_rect_ = true;
}

Layout::Rect Widget::GetVisibleRect() const {
    return has_visible_rect_ ? visible_rect_ : bounds_;
}

void Widget::SetTreeRecursive(WidgetTree* tree) {
    tree_ = tree;
    FlushPendingChildren();
    for (const auto& child : children_) {
        child->SetTreeRecursive(tree);
    }
}

void Widget::FlushPendingChildren() {
    if (pending_children_.empty()) {
        return;
    }
    const auto self = weak_from_this().lock();
    if (self == nullptr) {
        return;
    }
    auto pending = std::move(pending_children_);
    pending_children_.clear();
    for (auto& child : pending) {
        child->SetParent(self);
    }
}

void Widget::ShowOverlay(std::shared_ptr<Widget> overlay) {
    if (tree_ != nullptr) {
        tree_->ShowOverlay(std::move(overlay));
    }
}

void Widget::HideOverlay() {
    if (tree_ != nullptr) {
        tree_->HideOverlay();
    }
}

void Widget::ClearSubtreeInteractionState() {
    // Focus AND hover are per-widget flags; hiding/disabling a parent must
    // not leave descendants stuck in either state (they would repaint with
    // a stale highlight if the subtree is shown again).
    focused_ = false;
    focus_reason_ = FocusReason::kProgrammatic;
    hovered_ = false;
    for (const auto& child : children_) {
        child->ClearSubtreeInteractionState();
    }
}

void Widget::SetParent(std::shared_ptr<Widget> parent) {
    for (auto ancestor = parent; ancestor; ancestor = ancestor->GetParent()) {
        if (ancestor.get() == this) {
            return;
        }
    }

    const auto previous = parent_.lock();
    if (previous == parent) {
        return;
    }
    if (previous) {
        auto& siblings = previous->children_;
        siblings.erase(
            std::remove_if(
                siblings.begin(),
                siblings.end(),
                [this](const std::shared_ptr<Widget>& child) { return child.get() == this; }
            ),
            siblings.end()
        );
    }

    parent_ = parent;
    tree_ = parent ? parent->tree_ : nullptr;
    SetTreeRecursive(tree_);
    if (parent) {
        const auto self = weak_from_this().lock();
        if (self != nullptr &&
            std::none_of(
                parent->children_.begin(),
                parent->children_.end(),
                [this](const std::shared_ptr<Widget>& child) { return child.get() == this; }
            )) {
            parent->children_.push_back(self);
        }
    }
    // The retained canvas keeps last frame's pixels: both the vacated area
    // in the old parent and the adopted area in the new one must repaint,
    // and paint_dirty_ must reach the tree or no WM_PAINT is scheduled.
    if (previous) {
        previous->Invalidate();
    }
    if (parent) {
        parent->Invalidate();
    }
}

std::shared_ptr<Widget> Widget::GetParent() const {
    return parent_.lock();
}

void Widget::AddChild(std::shared_ptr<Widget> child) {
    if (child == nullptr || child.get() == this) {
        return;
    }

    const auto self = weak_from_this().lock();
    if (self == nullptr) {
        // Called while the widget is still under construction (e.g. inside
        // a make_shared<T> ctor): shared ownership does not exist yet, so
        // registration is deferred until the widget joins a WidgetTree —
        // SetTreeRecursive() flushes pending_children_.
        pending_children_.push_back(std::move(child));
        return;
    }
    for (auto ancestor = self; ancestor; ancestor = ancestor->GetParent()) {
        if (ancestor == child) {
            return;
        }
    }
    child->SetParent(self);
}

void Widget::RemoveChild(std::shared_ptr<Widget> child) {
    if (child != nullptr && child->GetParent().get() == this) {
        child->SetParent(nullptr);
    }
}

const std::vector<std::shared_ptr<Widget>>& Widget::GetChildren() const {
    return children_;
}

Layout::Rect Widget::GetBounds() const {
    return bounds_;
}

void Widget::SetBounds(const Layout::Rect& bounds) {
    // This is the funnel every Layout() implementation and direct-
    // placement host goes through, so the box-model contract (margin,
    // indent, fixed size, alignment) is resolved here — every container
    // honors it for every laid-out child with no per-container code.
    const Layout::Rect resolved = ResolveBoundsInCell(bounds);
    if (tree_ != nullptr && !tree_->LayoutInProgress() &&
        (resolved.x != bounds_.x || resolved.y != bounds_.y ||
         resolved.width != bounds_.width ||
         resolved.height != bounds_.height)) {
        // Moved/resized outside a layout pass: both old and new areas need
        // repainting or stale pixels remain.
        tree_->AddDamageRect(bounds_.Union(resolved));
    }
    bounds_ = resolved;
}

Layout::Rect Widget::ResolveBoundsInCell(const Layout::Rect& cell) const {
    // Fast path: with no box-model overrides the widget adopts the slot
    // verbatim — the legacy contract every existing widget relies on.
    if (margin_.IsEmpty() && indent_ <= 0 &&
        alignment_ == Alignment::Default &&
        fixed_width_ < 0.0f && fixed_height_ < 0.0f &&
        percent_width_ < 0.0f && percent_height_ < 0.0f &&
        aspect_ratio_ <= 0.0f &&
        min_width_ < 0.0f && max_width_ < 0.0f &&
        min_height_ < 0.0f && max_height_ < 0.0f) {
        return cell;
    }

    // 1. Margin, plus indent on the direction-aware leading edge.
    const bool rtl = EffectiveTextDirection() == TextDirection::Rtl;
    Layout::Insets insets = margin_;
    if (indent_ > 0) {
        if (rtl) {
            insets.right += static_cast<float>(indent_);
        } else {
            insets.left += static_cast<float>(indent_);
        }
    }
    Layout::Rect box = insets.Apply(cell);
    box.width = std::max(0.0f, box.width);
    box.height = std::max(0.0f, box.height);

    // 2. Per-axis placement: an unset axis fills the box unless a fixed
    //    extent clamps it (a fixed-size widget packs at the cell start,
    //    matching Qt's QLayout behavior for fixed-size widgets).
    const Alignment h = HorizontalAlignment(alignment_);
    const Alignment v = VerticalAlignment(alignment_);
    const Layout::Size preferred = GetPreferredSize();

    Layout::AlignMode hm;
    if (h == Alignment::Default || h == Alignment::HFill) {
        hm = Layout::AlignMode::Fill;
    } else if (h == Alignment::HCenter) {
        hm = Layout::AlignMode::Center;
    } else if (h == Alignment::Left ||
               (h == Alignment::Leading && !rtl) ||
               (h == Alignment::Trailing && rtl)) {
        hm = Layout::AlignMode::Leading;
    } else {  // Right, or direction-mirrored Leading/Trailing
        hm = Layout::AlignMode::Trailing;
    }
    if ((fixed_width_ >= 0.0f || percent_width_ >= 0.0f) &&
        hm == Layout::AlignMode::Fill) {
        hm = Layout::AlignMode::Leading;
    }

    Layout::AlignMode vm;
    if (v == Alignment::Default || v == Alignment::VFill) {
        vm = Layout::AlignMode::Fill;
    } else if (v == Alignment::VCenter) {
        vm = Layout::AlignMode::Center;
    } else if (v == Alignment::Top) {
        vm = Layout::AlignMode::Leading;
    } else {  // Bottom
        vm = Layout::AlignMode::Trailing;
    }
    if ((fixed_height_ >= 0.0f || percent_height_ >= 0.0f) &&
        vm == Layout::AlignMode::Fill) {
        vm = Layout::AlignMode::Leading;
    }

    // Percentage extents resolve against the margin-inset box - the
    // containing block of this layout model. They take precedence over
    // preferred size like fixed extents do; an explicit fixed extent
    // (should both somehow be set) wins over the percentage.
    const float eff_width =
        fixed_width_ >= 0.0f ? fixed_width_
        : percent_width_ >= 0.0f
            ? box.width * percent_width_ / 100.0f
            : preferred.width;
    const float eff_height =
        fixed_height_ >= 0.0f ? fixed_height_
        : percent_height_ >= 0.0f
            ? box.height * percent_height_ / 100.0f
            : preferred.height;
    Layout::Size desired{eff_width, eff_height};
    // min/max constraints clamp the desired extents; a fill axis still
    // fills, but the aligned result is clamped again below since fill
    // sizes come from the box rather than the desired size.
    if (min_width_ >= 0.0f) desired.width = std::max(desired.width, min_width_);
    if (max_width_ >= 0.0f) desired.width = std::min(desired.width, max_width_);
    if (min_height_ >= 0.0f) desired.height = std::max(desired.height, min_height_);
    if (max_height_ >= 0.0f) desired.height = std::min(desired.height, max_height_);
    Layout::Rect resolved = Layout::AlignedRect(box, desired, hm, vm);
    if (aspect_ratio_ > 0.0f && resolved.width > 0.0f) {
        // aspect-ratio: derive height from the resolved width, then
        // re-clamp against the cell so a tall ratio cannot overflow.
        const float wanted = resolved.width / aspect_ratio_;
        if (wanted <= box.height || fixed_height_ < 0.0f) {
            resolved.height = std::min(wanted, box.height);
        }
    }
    if (min_width_ >= 0.0f) resolved.width = std::max(resolved.width, min_width_);
    if (max_width_ >= 0.0f) resolved.width = std::min(resolved.width, max_width_);
    if (min_height_ >= 0.0f) resolved.height = std::max(resolved.height, min_height_);
    if (max_height_ >= 0.0f) resolved.height = std::min(resolved.height, max_height_);
    return resolved;
}

// ── Universal layout-geometry contract ──────────────────────────────

void Widget::SetAlignment(Alignment alignment) {
    if (alignment_ == alignment) {
        return;
    }
    alignment_ = alignment;
    RequestLayout();
    Invalidate();
}

void Widget::SetMargin(Layout::Insets margin) {
    if (margin_.left == margin.left && margin_.top == margin.top &&
        margin_.right == margin.right && margin_.bottom == margin.bottom) {
        return;
    }
    margin_ = margin;
    RequestLayout();
    Invalidate();
}

void Widget::SetIndent(int pixels) {
    const int clamped = std::max(0, pixels);
    if (indent_ == clamped) {
        return;
    }
    indent_ = clamped;
    RequestLayout();
    Invalidate();
}

void Widget::SetScaledContents(bool scaled) {
    if (scaled_contents_ == scaled) {
        return;
    }
    scaled_contents_ = scaled;
    Invalidate();
}

void Widget::Move(const Layout::Rect& rect) {
    SetBounds(rect);
}

void Widget::Move(int x, int y) {
    SetBounds(Layout::Rect{static_cast<float>(x), static_cast<float>(y),
                           bounds_.width, bounds_.height});
}

void Widget::Resize(int w, int h) {
    SetBounds(Layout::Rect{bounds_.x, bounds_.y,
                           static_cast<float>(w), static_cast<float>(h)});
}

void Widget::Resize(const Layout::Size& size) {
    SetBounds(Layout::Rect{bounds_.x, bounds_.y, size.width, size.height});
}

void Widget::SetFixedSize(const Layout::Size& size) {
    const float w = size.width >= 0.0f ? size.width : -1.0f;
    const float h = size.height >= 0.0f ? size.height : -1.0f;
    if (fixed_width_ == w && fixed_height_ == h) {
        return;
    }
    fixed_width_ = w;
    fixed_height_ = h;
    RequestLayout();
    Invalidate();
}

void Widget::SetFixedSize(float w, float h) {
    SetFixedSize(Layout::Size{w, h});
}

void Widget::SetFixedWidth(float w) {
    const float next = w >= 0.0f ? w : -1.0f;
    if (fixed_width_ == next) {
        return;
    }

    fixed_width_ = next;
    RequestLayout();
    Invalidate();
}

void Widget::SetPercentWidth(float pct) {
    if (percent_width_ == pct) return;
    percent_width_ = pct;
    RequestLayout();
    Invalidate();
}

void Widget::SetPercentHeight(float pct) {
    if (percent_height_ == pct) return;
    percent_height_ = pct;
    RequestLayout();
    Invalidate();
}

void Widget::SetAspectRatio(float ratio) {
    if (aspect_ratio_ == ratio) return;
    aspect_ratio_ = ratio;
    RequestLayout();
    Invalidate();
}

void Widget::SetFixedHeight(float h) {
    const float next = h >= 0.0f ? h : -1.0f;
    if (fixed_height_ == next) {
        return;
    }
    fixed_height_ = next;
    RequestLayout();
    Invalidate();
}

void Widget::SetMinWidth(float w) {
    if (min_width_ == w) return;
    min_width_ = w;
    RequestLayout();
    Invalidate();
}

void Widget::SetMaxWidth(float w) {
    if (max_width_ == w) return;
    max_width_ = w;
    RequestLayout();
    Invalidate();
}

void Widget::SetMinHeight(float h) {
    if (min_height_ == h) return;
    min_height_ = h;
    RequestLayout();
    Invalidate();
}

void Widget::SetMaxHeight(float h) {
    if (max_height_ == h) return;
    max_height_ = h;
    RequestLayout();
    Invalidate();
}

void Widget::ClearFixedSize() {
    if (fixed_width_ < 0.0f && fixed_height_ < 0.0f) {
        return;
    }
    fixed_width_ = -1.0f;
    fixed_height_ = -1.0f;
    RequestLayout();
    Invalidate();
}

void Widget::Invalidate() {
    paint_dirty_ = true;
    for (auto ancestor = GetParent(); ancestor; ancestor = ancestor->GetParent()) {
        ancestor->paint_dirty_ = true;
    }
    // Report this widget's bounds as the repaint region. Skipped during
    // layout — a layout request already forces a full repaint.
    if (tree_ != nullptr && !tree_->LayoutInProgress()) {
        tree_->AddDamageRect(bounds_);
    }
}

void Widget::Invalidate(const Layout::Rect& region) {
    paint_dirty_ = true;
    for (auto ancestor = GetParent(); ancestor; ancestor = ancestor->GetParent()) {
        ancestor->paint_dirty_ = true;
    }
    // Same damage reporting as Invalidate() but clipped to `region` —
    // keeps a moving element (playhead column) from repainting the whole
    // widget bounds.
    if (tree_ != nullptr && !tree_->LayoutInProgress()) {
        tree_->AddDamageRect(bounds_.Intersect(region));
    }
}

void Widget::RequestLayout() {
    layout_dirty_ = true;
    for (auto ancestor = GetParent(); ancestor; ancestor = ancestor->GetParent()) {
        ancestor->layout_dirty_ = true;
    }
}

void Widget::RenderFocusRing(
    Rendering::Renderer& renderer,
    const Theme::Tokens& tokens,
    float radius
) const {
    if (!IsFocusRingVisible()) {
        return;
    }
    constexpr float kRingOffset = 2.0f;
    const auto bounds = GetBounds();
    renderer.StrokeRect(
        Layout::Rect{
            bounds.x - kRingOffset,
            bounds.y - kRingOffset,
            bounds.width + 2.0f * kRingOffset,
            bounds.height + 2.0f * kRingOffset
        },
        tokens.ring,
        2.0f,
        radius + kRingOffset
    );
}

void Widget::TickTree(double dt_seconds) {
    if (!visible_) {
        return;
    }
    Tick(dt_seconds);
    for (const auto& child : children_) {
        if (child) {
            child->TickTree(dt_seconds);
        }
    }
}

Layout::Rect Widget::CenteredTextRect(
    Rendering::Renderer& renderer,
    std::string_view text,
    const Rendering::TextStyle& style,
    float horizontal_padding
) const {
    const auto bounds = GetBounds();
    const float width = std::max(0.0f, bounds.width - 2.0f * horizontal_padding);
    const auto sample = text.empty() ? std::string_view("Ag") : text;
    const float text_height = renderer.MeasureText(sample, style).height;
    const float y = bounds.y + std::max(0.0f, (bounds.height - text_height) * 0.5f);
    return Layout::Rect{bounds.x + horizontal_padding, y, width, text_height};
}

std::string EllipsizeText(Rendering::Renderer& renderer,
                          std::string_view text,
                          const Rendering::TextStyle& style,
                          float max_width) {
    if (max_width <= 0.0f || text.empty()) {
        return {};
    }
    if (renderer.MeasureText(text, style).width <= max_width) {
        return std::string(text);
    }
    constexpr std::string_view kEllipsis = "\xE2\x80\xA6";   // U+2026
    const float ell_w = renderer.MeasureText(kEllipsis, style).width;
    if (ell_w > max_width) {
        return {};
    }
    // Binary search the longest prefix that fits with the ellipsis
    // appended; candidates are always cut on a UTF-8 boundary so a
    // partial continuation byte never reaches the renderer.
    std::size_t lo = 0;
    std::size_t hi = text.size();
    while (lo < hi) {
        const std::size_t mid = (lo + hi + 1) / 2;
        std::size_t cut = mid;
        while (cut > 0 && cut < text.size() &&
               (static_cast<unsigned char>(text[cut]) & 0xC0u) ==
                   0x80u) {
            --cut;
        }
        const std::string candidate =
            std::string(text.substr(0, cut)) + std::string(kEllipsis);
        if (renderer.MeasureText(candidate, style).width <=
            max_width) {
            // Several byte offsets map to the same UTF-8 boundary. Advancing
            // to cut could keep lo unchanged forever on Cyrillic labels.
            lo = mid;
        } else {
            hi = mid - 1;
        }
    }
    while (lo && lo < text.size() &&
           (static_cast<unsigned char>(text[lo]) & 0xC0u) == 0x80u) --lo;
    return std::string(text.substr(0, lo)) + std::string(kEllipsis);
}

} // namespace XER::UI::Widgets
