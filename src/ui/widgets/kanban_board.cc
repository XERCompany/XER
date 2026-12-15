#include "widgets/kanban_board.h"
#include "style/style_values.h"

#include <algorithm>
#include <cmath>

#include "rendering/renderer.h"

namespace XER::UI::Widgets {

namespace {
constexpr float kColumnWidth = 220.0f;
constexpr float kColumnGap = 12.0f;
constexpr float kHeaderHeight = 30.0f;
constexpr float kCardHeight = 40.0f;
constexpr float kCardGap = 8.0f;
constexpr float kPad = 8.0f;
} // namespace

KanbanBoard::KanbanBoard() {
    SetFocusable(true);
}

std::shared_ptr<KanbanBoard> KanbanBoard::Create() {
    return std::shared_ptr<KanbanBoard>(new KanbanBoard());
}

void KanbanBoard::SetColumns(std::vector<Column> columns) {
    columns_ = std::move(columns);
    focus_col_ = focus_card_ = 0;
    picked_up_ = false;
    Invalidate();
}

void KanbanBoard::SetOnMove(
    std::function<void(const std::string&, int, int)> cb) {
    on_move_ = std::move(cb);
}

void KanbanBoard::MoveCard(int from_col, int from_idx, int to_col,
                           int to_idx) {
    if (from_col < 0 || from_col >= static_cast<int>(columns_.size())) return;
    auto& src = columns_[from_col].cards;
    if (from_idx < 0 || from_idx >= static_cast<int>(src.size())) return;
    if (to_col < 0 || to_col >= static_cast<int>(columns_.size())) return;
    Card card = src[from_idx];
    src.erase(src.begin() + from_idx);
    auto& dst = columns_[to_col].cards;
    to_idx = std::clamp(to_idx, 0, static_cast<int>(dst.size()));
    dst.insert(dst.begin() + to_idx, std::move(card));
    Invalidate();
}

void KanbanBoard::Layout(const Layout::Rect& bounds) {
    SetBounds(bounds);
}

bool KanbanBoard::HandleEvent(const Event& event) {
    if (!IsEnabled() || columns_.empty()) return false;
    const auto b = GetBounds();
    const int ncols = static_cast<int>(columns_.size());

    auto column_x = [&](int c) {
        return b.x + kPad +
               static_cast<float>(c) * (kColumnWidth + kColumnGap);
    };
    auto hit = [&](float x, float y, int& col, int& card) {
        col = -1;
        card = -1;
        for (int c = 0; c < ncols; ++c) {
            const float cx = column_x(c);
            if (x < cx || x > cx + kColumnWidth) continue;
            const auto& cards = columns_[c].cards;
            const float top = b.y + kPad + kHeaderHeight;
            for (int i = 0; i < static_cast<int>(cards.size()); ++i) {
                const float cy = top + static_cast<float>(i) *
                                           (kCardHeight + kCardGap);
                if (y >= cy && y < cy + kCardHeight) {
                    col = c;
                    card = i;
                    return true;
                }
            }
            col = c;
            card = -1;
            return true;  // inside the column but not on a card
        }
        return false;
    };

    if (event.type == Event::Type::KeyDown) {
        if (!picked_up_) {
            if (event.key == KeyCode::ArrowLeft ||
                event.key == KeyCode::ArrowRight) {
                focus_col_ = std::clamp(
                    focus_col_ +
                        (event.key == KeyCode::ArrowRight ? 1 : -1),
                    0, ncols - 1);
                focus_card_ = std::min(
                    focus_card_,
                    std::max(0, static_cast<int>(
                                    columns_[focus_col_].cards.size()) - 1));
                Invalidate();
                return true;
            }
            if (event.key == KeyCode::ArrowUp ||
                event.key == KeyCode::ArrowDown) {
                const int count = static_cast<int>(
                    columns_[focus_col_].cards.size());
                if (count > 0) {
                    focus_card_ = std::clamp(
                        focus_card_ +
                            (event.key == KeyCode::ArrowDown ? 1 : -1),
                        0, count - 1);
                    Invalidate();
                }
                return true;
            }
            if (event.key == KeyCode::Enter &&
                !columns_[focus_col_].cards.empty()) {
                snapshot_ = columns_;
                picked_up_ = true;
                Invalidate();
                return true;
            }
            return false;
        }
        // Picked up: arrows move the card within and across columns.
        if (event.key == KeyCode::Enter) {
            picked_up_ = false;
            const auto& cards = columns_[focus_col_].cards;
            if (focus_card_ < static_cast<int>(cards.size()) && on_move_) {
                on_move_(cards[focus_card_].id, focus_col_, focus_card_);
            }
            Invalidate();
            return true;
        }
        if (event.key == KeyCode::Escape) {
            columns_ = snapshot_;
            picked_up_ = false;
            Invalidate();
            return true;
        }
        if (event.key == KeyCode::ArrowLeft ||
            event.key == KeyCode::ArrowRight) {
            const int target = std::clamp(
                focus_col_ + (event.key == KeyCode::ArrowRight ? 1 : -1),
                0, ncols - 1);
            if (target != focus_col_) {
                const auto& cards = columns_[focus_col_].cards;
                if (focus_card_ < static_cast<int>(cards.size())) {
                    const int insert_at = std::min(
                        focus_card_,
                        static_cast<int>(columns_[target].cards.size()));
                    MoveCard(focus_col_, focus_card_, target, insert_at);
                    focus_col_ = target;
                    focus_card_ = insert_at;
                }
            }
            Invalidate();
            return true;
        }
        if (event.key == KeyCode::ArrowUp ||
            event.key == KeyCode::ArrowDown) {
            const int count = static_cast<int>(
                columns_[focus_col_].cards.size());
            const int target = std::clamp(
                focus_card_ + (event.key == KeyCode::ArrowDown ? 1 : -1),
                0, count - 1);
            if (target != focus_card_) {
                MoveCard(focus_col_, focus_card_, focus_col_, target);
                focus_card_ = target;
            }
            Invalidate();
            return true;
        }
        return true;
    }

    if (event.type == Event::Type::MouseDown) {
        int col, card;
        if (hit(event.position.x, event.position.y, col, card) &&
            card >= 0) {
            dragging_ = true;
            drag_col_ = col;
            drag_card_ = card;
            focus_col_ = col;
            focus_card_ = card;
            drag_x_ = event.position.x;
            drag_y_ = event.position.y;
            Invalidate();
            return true;
        }
        return false;
    }
    if (event.type == Event::Type::MouseMove && dragging_) {
        drag_x_ = event.position.x;
        drag_y_ = event.position.y;
        // Live-move into the target column so it opens a gap — the
        // onDragOver pattern from the kanban research.
        int col, card;
        if (hit(drag_x_, drag_y_, col, card)) {
            if (col != drag_col_) {
                const int insert_at =
                    card >= 0 ? card
                              : static_cast<int>(
                                    columns_[col].cards.size());
                MoveCard(drag_col_, drag_card_, col, insert_at);
                drag_col_ = col;
                drag_card_ = insert_at;
                focus_col_ = col;
                focus_card_ = insert_at;
            } else if (card >= 0 && card != drag_card_) {
                MoveCard(drag_col_, drag_card_, drag_col_, card);
                drag_card_ = card;
                focus_card_ = card;
            }
        }
        Invalidate();
        return true;
    }
    if (event.type == Event::Type::MouseUp && dragging_) {
        dragging_ = false;
        const auto& cards = columns_[drag_col_].cards;
        if (drag_card_ < static_cast<int>(cards.size()) && on_move_) {
            on_move_(cards[drag_card_].id, drag_col_, drag_card_);
        }
        drag_col_ = drag_card_ = -1;
        Invalidate();
        return true;
    }
    return false;
}

void KanbanBoard::Render(Rendering::Renderer& renderer,
                         const Theme::Tokens& tokens) {
    const auto b = GetBounds();
    if (b.width <= 0.0f) return;
    renderer.PushClip(b);

    const int ncols = static_cast<int>(columns_.size());
    for (int c = 0; c < ncols; ++c) {
        const float cx = b.x + kPad +
                         static_cast<float>(c) * (kColumnWidth + kColumnGap);
        if (cx > b.Right()) break;
        const Layout::Rect column{cx, b.y + kPad, kColumnWidth,
                                  b.height - 2.0f * kPad};
        renderer.FillRect(column, tokens.secondary, tokens.radius_medium);

        // Column header with the card count.
        Rendering::TextStyle header_style;
        header_style.size = 12.0f;
        header_style.weight = 600;
        header_style.color = tokens.foreground;
        if (const auto xer_css_computed = GetComputedStyle())
            CSS::ApplyCssTextOverrides(*xer_css_computed, &header_style);
        const std::string header =
            columns_[c].title + "  " +
            std::to_string(columns_[c].cards.size());
        renderer.DrawText(header,
                          {column.x + 10.0f, column.y + 6.0f,
                           column.width - 20.0f, kHeaderHeight - 10.0f},
                          header_style);

        const float top = column.y + kHeaderHeight;
        const auto& cards = columns_[c].cards;
        for (int i = 0; i < static_cast<int>(cards.size()); ++i) {
            const float cy = top + static_cast<float>(i) *
                                       (kCardHeight + kCardGap);
            if (cy + kCardHeight > column.Bottom()) break;
            const Layout::Rect card_rect{column.x + 6.0f, cy,
                                         column.width - 12.0f, kCardHeight};
            const bool focused =
                c == focus_col_ && i == focus_card_ && IsFocused();
            const bool held = picked_up_ && focused;
            const bool dragged =
                dragging_ && c == drag_col_ && i == drag_card_;

            renderer.FillRect(card_rect, tokens.surface,
                              tokens.radius_small);
            if (held) {
                renderer.StrokeRect(card_rect, tokens.accent, 1.5f,
                                    tokens.radius_small);
            } else if (dragged) {
                renderer.StrokeRect(card_rect, tokens.muted, 1.0f,
                                    tokens.radius_small);
            } else {
                renderer.StrokeRect(card_rect, tokens.border, 1.0f,
                                    tokens.radius_small);
                if (focused && IsFocusRingVisible()) {
                    renderer.StrokeRect(card_rect, tokens.ring, 1.5f,
                                        tokens.radius_small);
                }
            }

            Rendering::TextStyle card_style;
            card_style.size = 12.0f;
            card_style.color = tokens.foreground;
            if (const auto xer_css_computed = GetComputedStyle())
                CSS::ApplyCssTextOverrides(*xer_css_computed, &card_style);
            renderer.DrawText(cards[i].title,
                              {card_rect.x + 8.0f, card_rect.y + 5.0f,
                               card_rect.width - 16.0f,
                               card_rect.height - 10.0f},
                              card_style);
        }
    }
    renderer.PopClip();
}

Layout::Size KanbanBoard::GetMinSize() const {
    return {kColumnWidth + 2.0f * kPad, 140.0f};
}

Layout::Size KanbanBoard::GetPreferredSize() const {
    const float width = 2.0f * kPad +
        static_cast<float>(columns_.size()) * (kColumnWidth + kColumnGap);
    return {std::max(300.0f, width), 320.0f};
}

Layout::Size KanbanBoard::GetMaxSize() const {
    return {100000.0f, 100000.0f};
}

} // namespace XER::UI::Widgets
