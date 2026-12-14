#ifndef XER_UI_WIDGETS_KANBAN_BOARD_H
#define XER_UI_WIDGETS_KANBAN_BOARD_H

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Kanban board — columns of cards with drag-between-columns and the
// keyboard alternative the kanban research mandates: Enter picks a
// card up, arrows move it within and across columns, Enter drops,
// Escape restores the snapshot taken at pickup. Dragging is never the
// only way to move a card.
class KanbanBoard final : public Widget {
public:
    struct Card {
        std::string id;
        std::string title;
    };
    struct Column {
        std::string title;
        std::vector<Card> cards;
    };

    static std::shared_ptr<KanbanBoard> Create();

    void SetColumns(std::vector<Column> columns);
    const std::vector<Column>& GetColumns() const { return columns_; }
    // Fires once per committed move: card id, target column, index.
    void SetOnMove(
        std::function<void(const std::string&, int, int)> cb);

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

private:
    KanbanBoard();

    void MoveCard(int from_col, int from_idx, int to_col, int to_idx);

    std::vector<Column> columns_;
    // Keyboard focus/pickup state.
    int focus_col_ = 0;
    int focus_card_ = 0;
    bool picked_up_ = false;
    // Snapshot for Escape-restore.
    std::vector<Column> snapshot_;
    // Pointer drag state.
    bool dragging_ = false;
    int drag_col_ = -1;
    int drag_card_ = -1;
    float drag_x_ = 0.0f, drag_y_ = 0.0f;
    std::function<void(const std::string&, int, int)> on_move_;
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_KANBAN_BOARD_H
