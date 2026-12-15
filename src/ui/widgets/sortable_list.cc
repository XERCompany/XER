#include "widgets/sortable_list.h"
#include "style/style_values.h"

#include <algorithm>
#include <cmath>

#include "rendering/renderer.h"

namespace XER::UI::Widgets {

namespace {
constexpr float kRowHeight = 32.0f;
constexpr float kPadX = 8.0f;
constexpr float kGripWidth = 18.0f;
} // namespace

SortableList::SortableList() {
    SetFocusable(true);
}

std::shared_ptr<SortableList> SortableList::Create() {
    return std::shared_ptr<SortableList>(new SortableList());
}

void SortableList::SetItems(std::vector<std::string> items) {
    items_ = std::move(items);
    focused_row_ = 0;
    grabbed_row_ = -1;
    Invalidate();
}

void SortableList::SetOnReorder(
    std::function<void(const std::vector<std::string>&)> cb) {
    on_reorder_ = std::move(cb);
}

void SortableList::MoveItem(int from, int to) {
    const int n = static_cast<int>(items_.size());
    if (from < 0 || from >= n || to < 0 || to >= n || from == to) return;
    auto item = items_[from];
    items_.erase(items_.begin() + from);
    items_.insert(items_.begin() + to, std::move(item));
    Invalidate();
}

void SortableList::Layout(const Layout::Rect& bounds) {
    SetBounds(bounds);
}

bool SortableList::HandleEvent(const Event& event) {
    if (!IsEnabled() || items_.empty()) return false;
    const auto b = GetBounds();
    const int n = static_cast<int>(items_.size());

    auto row_at = [&](float y) -> int {
        const int row = static_cast<int>((y - b.y) / kRowHeight);
        return row >= 0 && row < n ? row : -1;
    };

    if (event.type == Event::Type::KeyDown) {
        if (grabbed_row_ < 0) {
            // Navigation: walk the rows; Space picks the row up.
            if (event.key == KeyCode::ArrowDown ||
                event.key == KeyCode::ArrowUp) {
                focused_row_ = std::clamp(
                    focused_row_ +
                        (event.key == KeyCode::ArrowDown ? 1 : -1),
                    0, n - 1);
                Invalidate();
                return true;
            }
            if (event.key == KeyCode::Home || event.key == KeyCode::End) {
                focused_row_ = event.key == KeyCode::Home ? 0 : n - 1;
                Invalidate();
                return true;
            }
            if (event.key == KeyCode::Space || event.key == KeyCode::Enter) {
                grabbed_row_ = focused_row_;
                original_index_ = focused_row_;
                Invalidate();
                return true;
            }
            return false;
        }
        // Grabbed: arrows move the proposed slot.
        if (event.key == KeyCode::ArrowDown ||
            event.key == KeyCode::ArrowUp) {
            const int to = std::clamp(
                grabbed_row_ + (event.key == KeyCode::ArrowDown ? 1 : -1),
                0, n - 1);
            if (to != grabbed_row_) {
                MoveItem(grabbed_row_, to);
                grabbed_row_ = to;
                focused_row_ = to;
            }
            Invalidate();
            return true;
        }
        if (event.key == KeyCode::Home || event.key == KeyCode::End) {
            const int to = event.key == KeyCode::Home ? 0 : n - 1;
            MoveItem(grabbed_row_, to);
            grabbed_row_ = to;
            focused_row_ = to;
            Invalidate();
            return true;
        }
        if (event.key == KeyCode::Space || event.key == KeyCode::Enter) {
            // Drop: commit the reorder.
            grabbed_row_ = -1;
            if (on_reorder_) on_reorder_(items_);
            Invalidate();
            return true;
        }
        if (event.key == KeyCode::Escape) {
            // Cancel: restore the original position.
            if (original_index_ != grabbed_row_) {
                MoveItem(grabbed_row_, original_index_);
                focused_row_ = original_index_;
            }
            grabbed_row_ = -1;
            Invalidate();
            return true;
        }
        return true;  // grabbed rows capture the keyboard
    }

    if (event.type == Event::Type::MouseDown) {
        const int row = row_at(event.position.y);
        if (row >= 0 && b.Contains(event.position)) {
            focused_row_ = row;
            drag_row_ = row;
            press_y_ = event.position.y;
            drag_y_ = event.position.y;
            dragging_ = false;  // becomes true past the threshold
            Invalidate();
            return true;
        }
        return false;
    }
    if (event.type == Event::Type::MouseMove && drag_row_ >= 0) {
        drag_y_ = event.position.y;
        if (!dragging_ &&
            std::fabs(drag_y_ - press_y_) > kRowHeight * 0.3f) {
            dragging_ = true;
        }
        if (dragging_) {
            // Swap when the pointer passes the midpoint of a neighbor.
            const int target_row = row_at(drag_y_);
            if (target_row >= 0 && target_row != drag_row_) {
                MoveItem(drag_row_, target_row);
                drag_row_ = target_row;
                focused_row_ = target_row;
            }
            Invalidate();
        }
        return true;
    }
    if (event.type == Event::Type::MouseUp && drag_row_ >= 0) {
        if (dragging_ && on_reorder_) on_reorder_(items_);
        drag_row_ = -1;
        dragging_ = false;
        Invalidate();
        return true;
    }
    return false;
}

void SortableList::Render(Rendering::Renderer& renderer,
                          const Theme::Tokens& tokens) {
    const auto b = GetBounds();
    if (b.width <= 0.0f) return;
    renderer.PushClip(b);

    Rendering::TextStyle style;
    style.size = 12.5f;
    if (const auto xer_css_computed = GetComputedStyle())
        CSS::ApplyCssTextOverrides(*xer_css_computed, &style);
    const int n = static_cast<int>(items_.size());
    for (int i = 0; i < n; ++i) {
        const float ry = b.y + static_cast<float>(i) * kRowHeight;
        if (ry > b.Bottom()) break;
        const Layout::Rect row{b.x, ry, b.width, kRowHeight};
        const bool focused = i == focused_row_ && IsFocused();
        const bool grabbed = i == grabbed_row_;
        const bool dragged = dragging_ && i == drag_row_;

        // Grabbed rows lift with accent; focused rows get the hover
        // wash; the dragged row reads as held.
        if (grabbed) {
            // Accent at low alpha — the picked-up lift.
            Theme::Color lift = tokens.accent;
            lift.a = 0.18f;
            renderer.FillRect(row, lift, tokens.radius_small);
            renderer.StrokeRect(row, tokens.accent, 1.5f,
                                tokens.radius_small);
        } else if (dragged) {
            renderer.FillRect(row, tokens.secondary, tokens.radius_small);
        } else if (focused) {
            renderer.FillRect(row, tokens.hover, tokens.radius_small);
            if (IsFocusRingVisible()) {
                renderer.StrokeRect(row, tokens.ring, 1.5f,
                                    tokens.radius_small);
            }
        }

        // Grip: two columns of dots — the visible handle the reordering
        // research insists on.
        const float gx = row.x + kPadX + 3.0f;
        const float gy = ry + kRowHeight * 0.5f;
        for (int col = 0; col < 2; ++col) {
            for (int dot = 0; dot < 3; ++dot) {
                const float dx = gx + col * 5.0f;
                const float dy = gy - 5.0f + dot * 5.0f;
                renderer.FillRect({dx, dy, 2.0f, 2.0f}, tokens.muted, 1.0f);
            }
        }

        style.color = tokens.foreground;
        renderer.DrawText(items_[i],
                          {row.x + kPadX + kGripWidth, ry + 4.0f,
                           row.width - kPadX * 2.0f - kGripWidth,
                           kRowHeight - 8.0f},
                          style);

        // Position number right-aligned — the ordered-list cue.
        Rendering::TextStyle pos_style;
        pos_style.size = 10.0f;
        pos_style.color = tokens.muted;
        if (const auto xer_css_computed = GetComputedStyle())
            CSS::ApplyCssTextOverrides(*xer_css_computed, &pos_style);
        const std::string pos = std::to_string(i + 1);
        const float pw = renderer.MeasureText(pos, pos_style).width;
        renderer.DrawText(pos,
                          {row.Right() - pw - kPadX, ry + 9.0f, pw + 1.0f,
                           kRowHeight - 12.0f},
                          pos_style);
    }
    renderer.PopClip();
}

Layout::Size SortableList::GetMinSize() const { return {160.0f, kRowHeight}; }

Layout::Size SortableList::GetPreferredSize() const {
    return {280.0f, kRowHeight * static_cast<float>(items_.size())};
}

Layout::Size SortableList::GetMaxSize() const {
    return {100000.0f, 100000.0f};
}

} // namespace XER::UI::Widgets
