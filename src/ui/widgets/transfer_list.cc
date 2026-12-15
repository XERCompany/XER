#include "widgets/transfer_list.h"

#include <algorithm>
#include <chrono>

#include "rendering/renderer.h"
#include "style/style_values.h"

namespace XER::UI::Widgets {

namespace {
constexpr float kRowHeight = 26.0f;
constexpr float kTitleHeight = 20.0f;
constexpr float kGap = 8.0f;
constexpr float kCenterWidth = 44.0f;
constexpr float kButtonHeight = 26.0f;
constexpr float kButtonGap = 6.0f;
constexpr float kListPadding = 4.0f;
} // namespace

TransferList::TransferList() {
    SetFocusable(true);
}

std::shared_ptr<TransferList> TransferList::Create() {
    return std::shared_ptr<TransferList>(new TransferList());
}

void TransferList::SetAvailable(std::vector<std::string> items) {
    available_ = std::move(items);
    sel_available_.assign(available_.size(), false);
    Invalidate();
}

void TransferList::SetChosen(std::vector<std::string> items) {
    chosen_ = std::move(items);
    sel_chosen_.assign(chosen_.size(), false);
    Invalidate();
}

void TransferList::SetTitles(std::string available_title,
                             std::string chosen_title) {
    available_title_ = std::move(available_title);
    chosen_title_ = std::move(chosen_title);
    Invalidate();
}

void TransferList::SetOnChange(std::function<void()> cb) {
    on_change_ = std::move(cb);
}

std::vector<std::string>& TransferList::Items(int side) {
    return side == 0 ? available_ : chosen_;
}

const std::vector<std::string>& TransferList::Items(int side) const {
    return side == 0 ? available_ : chosen_;
}

void TransferList::Layout(const Layout::Rect& bounds) {
    SetBounds(bounds);
}

Layout::Rect TransferList::ListRect(int side) const {
    const auto b = GetBounds();
    const float list_w =
        (b.width - kCenterWidth - 2.0f * kGap) * 0.5f;
    const float x = side == 0
        ? b.x
        : b.x + list_w + kCenterWidth + 2.0f * kGap;
    return {x, b.y + kTitleHeight + 4.0f, list_w,
            b.height - kTitleHeight - 4.0f};
}

Layout::Rect TransferList::ButtonRect(bool move_right) const {
    const auto b = GetBounds();
    const float cx = b.x + (b.width - kCenterWidth) * 0.5f;
    const float cy = b.y + b.height * 0.5f;
    // Four buttons: move-right, move-left stacked centered.
    const float total = 2.0f * kButtonHeight + kButtonGap;
    const float top = cy - total * 0.5f;
    return {cx, move_right ? top : top + kButtonHeight + kButtonGap,
            kCenterWidth, kButtonHeight};
}

void TransferList::MoveSelected(bool to_chosen) {
    auto& from = Items(to_chosen ? 0 : 1);
    auto& to = Items(to_chosen ? 1 : 0);
    auto& sel = to_chosen ? sel_available_ : sel_chosen_;
    std::vector<std::string> remaining;
    std::vector<bool> remaining_sel;
    bool moved = false;
    for (std::size_t i = 0; i < from.size(); ++i) {
        if (i < sel.size() && sel[i]) {
            to.push_back(from[i]);
            moved = true;
        } else {
            remaining.push_back(from[i]);
            remaining_sel.push_back(false);
        }
    }
    if (!moved) return;
    from = std::move(remaining);
    sel.assign(from.size(), false);
    (void)remaining_sel;
    (to_chosen ? sel_chosen_ : sel_available_)
        .assign(to.size(), false);
    if (on_change_) on_change_();
    Invalidate();
}

void TransferList::MoveAll(bool to_chosen) {
    auto& from = Items(to_chosen ? 0 : 1);
    auto& to = Items(to_chosen ? 1 : 0);
    if (from.empty()) return;
    for (auto& item : from) to.push_back(std::move(item));
    from.clear();
    (to_chosen ? sel_available_ : sel_chosen_).clear();
    (to_chosen ? sel_chosen_ : sel_available_).assign(to.size(), false);
    if (on_change_) on_change_();
    Invalidate();
}

bool TransferList::HandleEvent(const Event& event) {
    if (!IsEnabled()) return false;
    switch (event.type) {
        case Event::Type::Click: {
            const auto& p = event.position;
            for (int btn = 0; btn < 2; ++btn) {
                if (ButtonRect(btn == 0).Contains(p)) {
                    MoveSelected(btn == 0);
                    return true;
                }
            }
            for (int side = 0; side < 2; ++side) {
                const auto lr = ListRect(side);
                if (!lr.Contains(p)) continue;
                focused_side_ = side;
                const auto& items = Items(side);
                const int row = static_cast<int>(
                    (p.y - lr.y - kListPadding + scroll_[side]) / kRowHeight);
                if (row >= 0 && row < static_cast<int>(items.size())) {
                    cursor_ = row;
                    // Double-click detection — there is no event type for
                    // it, so clicks on the same row within the platform
                    // window count as one gesture: move the item across
                    // immediately.
                    const auto now = std::chrono::steady_clock::now();
                    const bool double_click =
                        side == last_click_side_ && row == last_click_row_ &&
                        now - last_click_time_ < std::chrono::milliseconds(500);
                    last_click_time_ = now;
                    last_click_side_ = side;
                    last_click_row_ = row;
                    if (double_click) {
                        auto& sel = side == 0 ? sel_available_ : sel_chosen_;
                        std::fill(sel.begin(), sel.end(), false);
                        if (static_cast<std::size_t>(row) < sel.size()) {
                            sel[row] = true;
                        }
                        MoveSelected(side == 0);
                        return true;
                    }
                    auto& sel = side == 0 ? sel_available_ : sel_chosen_;
                    if (static_cast<std::size_t>(row) < sel.size()) {
                        sel[row] = !sel[row];
                    }
                    Invalidate();
                }
                return true;
            }
            return false;
        }
        case Event::Type::MouseMove: {
            const auto& p = event.position;
            int side = -1, row = -1;
            for (int s = 0; s < 2; ++s) {
                if (ListRect(s).Contains(p)) {
                    side = s;
                    row = static_cast<int>(
                        (p.y - ListRect(s).y - kListPadding + scroll_[s]) /
                        kRowHeight);
                    if (row >= static_cast<int>(Items(s).size())) row = -1;
                    break;
                }
            }
            if (side != hovered_side_ || row != hovered_row_) {
                hovered_side_ = side;
                hovered_row_ = row;
                Invalidate();
            }
            return side >= 0;
        }
        case Event::Type::MouseWheel: {
            const auto& p = event.position;
            for (int s = 0; s < 2; ++s) {
                const auto lr = ListRect(s);
                if (!lr.Contains(p)) continue;
                const float content =
                    kRowHeight * static_cast<float>(Items(s).size());
                const float max_scroll =
                    std::max(0.0f, content - lr.height + 2.0f * kListPadding);
                scroll_[s] = std::clamp(
                    scroll_[s] - static_cast<float>(event.wheel_delta) /
                                     120.0f * kRowHeight * 3.0f,
                    0.0f, max_scroll);
                Invalidate();
                return true;
            }
            return false;
        }
        case Event::Type::KeyDown: {
            const auto& items = Items(focused_side_);
            auto& sel = focused_side_ == 0 ? sel_available_ : sel_chosen_;
            const int count = static_cast<int>(items.size());
            if (event.key == KeyCode::ArrowUp ||
                event.key == KeyCode::ArrowDown) {
                if (count == 0) return true;
                const int delta =
                    event.key == KeyCode::ArrowDown ? 1 : -1;
                cursor_ = std::clamp(cursor_ + delta, 0, count - 1);
                Invalidate();
                return true;
            }
            if (event.key == KeyCode::Space) {
                if (cursor_ >= 0 && static_cast<std::size_t>(cursor_) < sel.size()) {
                    sel[cursor_] = !sel[cursor_];
                    Invalidate();
                }
                return true;
            }
            // Ctrl+arrows move the selection across — the direct keyboard
            // path so the center buttons aren't required.
            if ((event.key == KeyCode::ArrowRight ||
                 event.key == KeyCode::ArrowLeft) && event.is_ctrl) {
                const bool right = event.key == KeyCode::ArrowRight;
                if (right != (focused_side_ == 1)) {
                    MoveSelected(right);
                }
                return true;
            }
            // Plain Left/Right hop the focus between the two lists.
            if (event.key == KeyCode::ArrowRight && focused_side_ == 0) {
                focused_side_ = 1;
                cursor_ = std::min(cursor_,
                                   std::max(0, static_cast<int>(chosen_.size()) - 1));
                Invalidate();
                return true;
            }
            if (event.key == KeyCode::ArrowLeft && focused_side_ == 1) {
                focused_side_ = 0;
                cursor_ = std::min(cursor_,
                                   std::max(0, static_cast<int>(available_.size()) - 1));
                Invalidate();
                return true;
            }
            return false;
        }
        default:
            return false;
    }
}

void TransferList::Render(Rendering::Renderer& renderer,
                          const Theme::Tokens& tokens) {
    const auto b = GetBounds();
    if (b.width <= 0.0f) return;

    Rendering::TextStyle title_style;
    title_style.size = 11.0f;
    title_style.weight = 600;
    title_style.color = tokens.muted;
    if (const auto xer_css_computed = GetComputedStyle())
        CSS::ApplyCssTextOverrides(*xer_css_computed, &title_style);

    for (int side = 0; side < 2; ++side) {
        const auto lr = ListRect(side);
        const auto& items = Items(side);
        const auto& sel = side == 0 ? sel_available_ : sel_chosen_;

        // Title above the list.
        renderer.DrawText(side == 0 ? available_title_ : chosen_title_,
                          {lr.x + 2.0f, b.y, lr.width, kTitleHeight},
                          title_style);

        // List chrome; the focused list carries the accent border.
        renderer.FillRect(lr, tokens.surface, tokens.radius_small);
        const bool focused = focused_side_ == side && IsFocused();
        renderer.StrokeRect(lr, focused ? tokens.accent : tokens.border,
                            focused ? 1.5f : 1.0f, tokens.radius_small);

        renderer.PushClip(lr);
        for (std::size_t i = 0; i < items.size(); ++i) {
            const float iy = lr.y + kListPadding +
                kRowHeight * static_cast<float>(i) - scroll_[side];
            if (iy + kRowHeight < lr.y || iy > lr.Bottom()) continue;
            const Layout::Rect row{lr.x + 2.0f, iy, lr.width - 4.0f,
                                   kRowHeight};
            const bool selected =
                i < sel.size() && sel[i];
            const bool hovered = static_cast<int>(i) == hovered_row_ &&
                                 side == hovered_side_;
            const bool is_cursor = focused &&
                static_cast<int>(i) == cursor_;
            if (selected) {
                Theme::Color c = tokens.accent;
                c.a *= 0.22f;
                renderer.FillRect(row, c, tokens.radius_small);
            } else if (hovered) {
                renderer.FillRect(row, tokens.hover, tokens.radius_small);
            }
            if (is_cursor) {
                renderer.StrokeRect(row, tokens.ring, 1.0f,
                                    tokens.radius_small);
            }
            Rendering::TextStyle row_style;
            row_style.size = 12.0f;
            row_style.color = tokens.foreground;
            if (const auto xer_css_computed = GetComputedStyle())
                CSS::ApplyCssTextOverrides(*xer_css_computed, &row_style);
            renderer.DrawText(items[i],
                              {row.x + 8.0f, iy + 4.0f, row.width - 16.0f,
                               kRowHeight - 6.0f},
                              row_style);
        }
        if (items.empty()) {
            Rendering::TextStyle empty_style;
            empty_style.size = 11.0f;
            empty_style.color = tokens.muted;
            if (const auto xer_css_computed = GetComputedStyle())
                CSS::ApplyCssTextOverrides(*xer_css_computed, &empty_style);
            renderer.DrawText("No items",
                              {lr.x + 10.0f, lr.y + 8.0f, lr.width - 20.0f,
                               kRowHeight},
                              empty_style);
        }
        renderer.PopClip();
    }

    // Center buttons: chevrons right/left. Disabled look when the source
    // selection is empty.
    for (int btn = 0; btn < 2; ++btn) {
        const bool move_right = btn == 0;
        const auto br = ButtonRect(move_right);
        const auto& sel = move_right ? sel_available_ : sel_chosen_;
        const bool any = std::any_of(sel.begin(), sel.end(),
                                     [](bool v) { return v; });
        renderer.FillRect(br, tokens.surface, tokens.radius_small);
        renderer.StrokeRect(br, tokens.border, 1.0f, tokens.radius_small);
        Theme::Color glyph = any ? tokens.foreground : tokens.muted;
        const float cx = br.x + br.width * 0.5f;
        const float cy = br.y + br.height * 0.5f;
        const float dir = move_right ? 1.0f : -1.0f;
        renderer.DrawLine({cx - dir * 3.0f, cy - 5.0f},
                          {cx + dir * 3.0f, cy}, glyph, 1.8f);
        renderer.DrawLine({cx + dir * 3.0f, cy},
                          {cx - dir * 3.0f, cy + 5.0f}, glyph, 1.8f);
    }
}

Layout::Size TransferList::GetMinSize() const { return {320.0f, 140.0f}; }

Layout::Size TransferList::GetPreferredSize() const {
    return {440.0f, 220.0f};
}

Layout::Size TransferList::GetMaxSize() const {
    return {100000.0f, 100000.0f};
}

} // namespace XER::UI::Widgets
