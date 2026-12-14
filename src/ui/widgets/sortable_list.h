#ifndef XER_UI_WIDGETS_SORTABLE_LIST_H
#define XER_UI_WIDGETS_SORTABLE_LIST_H

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Sortable list — drag-to-reorder with the accessible keyboard model
// from the reordering research: dragging is never the only way. Focus
// a row, Space picks it up, arrows move the proposed slot, Space/Enter
// drops, Escape restores the original order, Home/End jump to the
// ends. Pointer: press a row and drag past the midpoint of a neighbor
// to swap slots.
class SortableList final : public Widget {
public:
    static std::shared_ptr<SortableList> Create();

    void SetItems(std::vector<std::string> items);
    const std::vector<std::string>& GetItems() const { return items_; }
    // Fires once per committed order change with the new order.
    void SetOnReorder(std::function<void(const std::vector<std::string>&)> cb);

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

private:
    SortableList();

    void MoveItem(int from, int to);

    std::vector<std::string> items_;
    int focused_row_ = 0;
    int grabbed_row_ = -1;         // keyboard pickup state
    int original_index_ = -1;      // for Escape restore
    // Pointer drag state.
    bool dragging_ = false;
    int drag_row_ = -1;
    float drag_y_ = 0.0f;
    float press_y_ = 0.0f;
    std::function<void(const std::vector<std::string>&)> on_reorder_;
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_SORTABLE_LIST_H
